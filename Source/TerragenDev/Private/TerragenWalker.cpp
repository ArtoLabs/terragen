#include "TerragenWalker.h"

#include "Animation/AnimSequenceBase.h"
#include "Animation/BlendSpace.h"
#include "Camera/CameraTypes.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/HitResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetData.h"
#include "TerragenWalkerAnim.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	TAutoConsoleVariable<float> CVarMouseSpeed(TEXT("Walker.MouseSpeed"), 1, TEXT("How fast the test character's camera turns with the mouse."));
	TAutoConsoleVariable<float> CVarMouseSmoothing(TEXT("Walker.MouseSmoothing"), 0.05f, TEXT("Seconds over which the test character's camera spreads out mouse movement. 0 follows the mouse exactly."));

	TAutoConsoleVariable<float> CVarWalkSpeed(TEXT("Walker.WalkSpeed"), 2.2f, TEXT("How fast the test character walks, in metres per second."));
	TAutoConsoleVariable<float> CVarRunSpeed(TEXT("Walker.RunSpeed"), 6, TEXT("How fast the test character runs, in metres per second."));

	/** Speeds in cm/s at which the mannequin's feet stand still on the ground, and its blend space's positions for them */
	constexpr float WalkMadeFor = 300, RunMadeFor = 600;

	/** How much of a gap is left after some time, for closing gaps smoothly at any frame rate */
	double Left(double DeltaSeconds, double Seconds)
	{
		return Seconds > 0 ? FMath::Exp(-DeltaSeconds / Seconds) : 0;
	}
}

ATerragenDevGameMode::ATerragenDevGameMode()
{
	DefaultPawnClass = ATerragenWalker::StaticClass();
}

ATerragenWalker::ATerragenWalker()
{
	PrimaryActorTick.bCanEverTick = true;
	bUseControllerRotationYaw = false;
	SpawnCollisionHandlingMethod = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	GetCapsuleComponent()->InitCapsuleSize(34, 90);

	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->MaxWalkSpeed = 350;
	Move->MaxAcceleration = 1200;
	Move->BrakingDecelerationWalking = 1200;
	Move->JumpZVelocity = 420;
	Move->AirControl = 0.3f;
	Move->SetWalkableFloorAngle(46);
	Move->bOrientRotationToMovement = false;
	Move->RotationRate = FRotator::ZeroRotator;

	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(GetCapsuleComponent());
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Shape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	Body->SetStaticMesh(Shape.Object);
	Body->SetRelativeScale3D(FVector(0.45, 0.45, 1.75));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	// Unreal's own mannequin is test content, so it may not be there
	if (FPackageName::DoesPackageExist(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple")))
	{
		static ConstructorHelpers::FObjectFinder<USkeletalMesh> Manny(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
		static ConstructorHelpers::FObjectFinder<UBlendSpace> Walk(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/BS_Idle_Walk_Run.BS_Idle_Walk_Run"));
		static ConstructorHelpers::FObjectFinder<UAnimSequenceBase> Fall(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jump/MM_Fall_Loop.MM_Fall_Loop"));
		Figure = Manny.Object;
		Walking = Walk.Object;
		Falling = Fall.Object;
	}
	GetMesh()->SetRelativeLocationAndRotation(FVector(0, 0, -92), FRotator(0, -90, 0));
}

void ATerragenWalker::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	if (Figure && Walking && Falling && Cast<APlayerController>(NewController))
	{
		GetMesh()->SetSkeletalMesh(Figure);
		GetMesh()->SetAnimInstanceClass(UTerragenWalkerAnim::StaticClass());
		Play(Walking);
		Body->SetVisibility(false);
	}
}

void ATerragenWalker::Play(UAnimationAsset* Animation)
{
	if (UTerragenWalkerAnim* Playing = Cast<UTerragenWalkerAnim>(GetMesh()->GetAnimInstance()))
	{
		Playing->SetAnimationAsset(Animation, true);
		Playing->SetPlaying(true);
	}
}

FVector ATerragenWalker::GetFeet() const
{
	return GetActorLocation() - GetActorUpVector() * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
}

float ATerragenWalker::Pressed(const FKey& Key) const
{
	const APlayerController* Player = Cast<APlayerController>(Controller);
	return Player && Player->IsInputKeyDown(Key) ? 1.f : 0.f;
}

void ATerragenWalker::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::SpaceBar, IE_Pressed, this, &ACharacter::Jump);
	Input->BindKey(EKeys::SpaceBar, IE_Released, this, &ACharacter::StopJumping);
	Input->BindKey(EKeys::CapsLock, IE_Pressed, this, &ATerragenWalker::SwitchPace);
	Input->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &ATerragenWalker::ZoomIn);
	Input->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &ATerragenWalker::ZoomOut);
}

void ATerragenWalker::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Planet.IsValid())
	{
		Planet = UTerragenSubsystem::FindPlanetAt(this, GetActorLocation());
	}
	if (!Planet.IsValid() || !Planet->HasPlanet())
	{
		// Without this, an empty level is just a black screen
		GEngine->AddOnScreenDebugMessage(uint64(GetUniqueID()), 1, FColor::White, TEXT("There is no planet in this level.\nMake one with Tools > Terragen Planet Builder."), true, FVector2D(1.5, 1.5));
		return;
	}
	// Gravity always pulls towards the planet's centre
	const FVector Up = Planet->GetUpVector(GetActorLocation());
	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->SetGravityDirection(-Up);

	const APlayerController* Player = Cast<APlayerController>(Controller);
	FVector Want = Wish;
	if (Player)
	{
		// A mouse reports in steps that don't match the frames. Showing each step at once looks jerky, so spread them out.
		float X = 0, Y = 0;
		Player->GetInputMouseDelta(X, Y);
		Turn += FVector2D(X, Y) * CVarMouseSpeed.GetValueOnGameThread();
		const FVector2D Now = Turn * (1 - Left(DeltaSeconds, CVarMouseSmoothing.GetValueOnGameThread()));
		Turn -= Now;
		Heading = Heading.RotateAngleAxis(Now.X, Up);
		Pitch = FMath::Clamp(Pitch + float(Now.Y), -75.f, 60.f);
	}
	else if (!Wish.IsNearlyZero())
	{
		Heading = Wish;
	}
	Heading = FVector::VectorPlaneProject(Heading, Up).GetSafeNormal();
	if (Heading.IsNearlyZero())
	{
		FVector Unused;
		Up.FindBestAxisVectors(Heading, Unused);
	}
	if (Player)
	{
		Want = Heading * (Pressed(EKeys::W) - Pressed(EKeys::S)) + (Up ^ Heading) * (Pressed(EKeys::D) - Pressed(EKeys::A));
		const bool bRun = bRunning || Pressed(EKeys::LeftShift) > 0;
		Move->MaxWalkSpeed = FMath::Max((bRun ? CVarRunSpeed : CVarWalkSpeed).GetValueOnGameThread(), 0.1f) * 100;
		// Turn towards where the feet go, and not with the camera
		Facing = FVector::VectorPlaneProject(Facing, Up).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Heading);
		if (!Want.IsNearlyZero())
		{
			const double Angle = FMath::RadiansToDegrees(FMath::Atan2((Facing ^ Want) | Up, Facing | Want));
			Facing = Facing.RotateAngleAxis(Angle * (1 - Left(DeltaSeconds, 0.09)), Up);
		}
		Animate(Up, DeltaSeconds);
	}
	else
	{
		Facing = Heading;
	}
	SetActorRotation(FRotationMatrix::MakeFromXZ(Facing, Up).ToQuat());

	// Never step onto ground that has not loaded
	if (!Planet->IsReady(GetActorLocation()))
	{
		Waited += DeltaSeconds;
		bWaiting = true;
		Move->DisableMovement();
		return;
	}
	if (bWaiting)
	{
		bWaiting = false;
		Move->SetMovementMode(MOVE_Falling);
	}
	const TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe> Data = Planet->GetData();
	const FVector Feet = Planet->GetActorQuat().UnrotateVector(GetFeet() - Planet->GetActorLocation());
	Sunk = FMath::Max(Sunk, float(Data->Grid.Radius + Data->Sample(Feet.GetSafeNormal(), false).Altitude - Feet.Size()));
	AddMovementInput(Want.GetClampedToMaxSize(1));
}

void ATerragenWalker::Animate(const FVector& Up, float DeltaSeconds)
{
	if (!GetMesh()->GetSkeletalMeshAsset())
	{
		return;
	}
	// Small drops while walking downhill are not falls
	const bool bWasInAir = InAir > 0.2f;
	const bool bAir = GetCharacterMovement()->IsFalling();
	InAir = !bAir ? 0 : (GetVelocity() | Up) > 200 ? 1 : InAir + DeltaSeconds;
	if (bWasInAir != InAir > 0.2f)
	{
		Play(bWasInAir ? static_cast<UAnimationAsset*>(Walking) : Falling);
	}
	UTerragenWalkerAnim* Playing = Cast<UTerragenWalkerAnim>(GetMesh()->GetAnimInstance());
	if (!Playing)
	{
		return;
	}
	const float Speed = float(FVector::VectorPlaneProject(GetVelocity(), Up).Size());
	Pace = FMath::Lerp(Speed, Pace, float(Left(DeltaSeconds, 0.08)));
	if (InAir <= 0.2f)
	{
		// Either walk or run, and take the steps as fast as the ground goes by. A mix of the two would slide, because their feet touch down at different times.
		bRunSteps = Pace > (bRunSteps ? 360 : 420);
		RunShare = FMath::Lerp(bRunSteps ? 1.f : 0.f, RunShare, float(Left(DeltaSeconds, 0.08)));
		const float MadeFor = FMath::Lerp(WalkMadeFor, RunMadeFor, RunShare) * FMath::Min(Pace / 80, 1.f);
		// The first number is the direction, and it always goes forwards
		Playing->SetBlendSpacePosition(FVector(0, MadeFor, 0));
		Playing->SetPlayRate(MadeFor > 5 ? Pace / MadeFor : 1);
	}
}

void ATerragenWalker::CalcCamera(float DeltaSeconds, FMinimalViewInfo& Out)
{
	const bool bPlanet = Planet.IsValid() && Planet->HasPlanet();
	const FVector Up = bPlanet ? Planet->GetUpVector(GetActorLocation()) : FVector::UpVector;
	const FVector View = (Heading * FMath::Cos(FMath::DegreesToRadians(Pitch)) + Up * FMath::Sin(FMath::DegreesToRadians(Pitch))).GetSafeNormal();

	// Follow softly, most of all up and down, so that uneven ground does not shake the picture
	const FVector Wanted = GetActorLocation() + Up * 60;
	FVector Behind = Focus - Wanted;
	if (Reach == 0 || Behind.Size() > 400)
	{
		Behind = FVector::ZeroVector;
		Reach = Zoom;
	}
	const FVector Height = Up * (Behind | Up);
	Focus = Wanted + (Behind - Height) * Left(DeltaSeconds, 0.05) + Height * Left(DeltaSeconds, 0.12);

	// Stay above the land and the water: come closer until there is room
	double Free = Zoom;
	if (bPlanet)
	{
		const FTerragenSurfaceSample Here = Planet->SampleSurface(Focus);
		// Somebody walking on the bottom of a lake is seen from under water
		const bool bAboveWater = ((Focus - Here.Position) | Here.Up) > Here.WaterDepth;
		constexpr int32 Steps = 12;
		double Before = 60;
		for (int32 I = 1; I <= Steps; ++I)
		{
			const FTerragenSurfaceSample Ground = Planet->SampleSurface(Focus - View * (Zoom * I / Steps));
			const double Room = ((Focus - View * (Zoom * I / Steps) - Ground.Position) | Ground.Up) - (bAboveWater ? Ground.WaterDepth : 0) - 35;
			if (Room < 0)
			{
				Free = Zoom * (I - 1 + Before / (Before - Room)) / Steps;
				break;
			}
			Before = Room;
		}
	}
	// Trunks and branches in between would hide the player, so go in front of them, but never right up to the player's back
	double Closer = 0.05;
	constexpr double Start = 60, Closest = 150;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(WalkerCamera), true, this);
	// Thinner probes are for a player who stands among branches, where a wide one is stuck from the start
	for (const float Width : {40.f, 14.f, 2.f})
	{
		FHitResult Hit;
		if (Free <= Closest || !GetWorld()->SweepSingleByChannel(Hit, Focus - View * Start, Focus - View * Free, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Width), Query))
		{
			break;
		}
		if (!Hit.bStartPenetrating)
		{
			Free = FMath::Min(Free, FMath::Max(Start + Hit.Distance, Closest));
			Closer = 0.1;
			break;
		}
	}
	// Quickly closer, slowly away again. Otherwise the picture pumps in a wood.
	Reach = Free + (Reach - Free) * Left(DeltaSeconds, Free < Reach ? Closer : 0.7);

	Out.Location = Focus - View * Reach;
	Out.Rotation = FRotationMatrix::MakeFromXZ(View, Up).Rotator();
	Out.FOV = 80;
	// Too close to look at the body
	GetMesh()->SetOwnerNoSee(Reach < 70);
	Body->SetOwnerNoSee(Reach < 70);
}

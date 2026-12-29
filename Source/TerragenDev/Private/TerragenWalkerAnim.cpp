#include "TerragenWalkerAnim.h"

#include "Animation/AnimNodeBase.h"
#include "Animation/AnimSingleNodeInstanceProxy.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "TwoBoneIK.h"

namespace
{
	TAutoConsoleVariable<bool> CVarPlantFeet(TEXT("Walker.PlantFeet"), true, TEXT("Bends the test character's legs so that both feet stand on slopes and stones."));

	struct FWalkerProxy : public FAnimSingleNodeInstanceProxy
	{
		/** How far the ground under the left and the right foot is above the flat floor the animation was made for, in cm */
		float Lift[2] = {0, 0};
		/** Which way the ground under each foot faces, in the mesh's own space */
		FVector Normal[2] = {FVector::UpVector, FVector::UpVector};
		/** How far the hips move up, in cm. Below 0 when one foot has to reach down. */
		float Hips = 0;

		explicit FWalkerProxy(UAnimInstance* Owner) : FAnimSingleNodeInstanceProxy(Owner) {}

		/** Runs on a worker thread */
		virtual bool Evaluate(FPoseContext& Output) override
		{
			const bool bDone = FAnimSingleNodeInstanceProxy::Evaluate(Output);
			const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
			const auto Find = [&Bones](const TCHAR* Name)
			{
				const int32 Bone = Bones.GetPoseBoneIndexForBoneName(Name);
				return Bone == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bone));
			};
			const FCompactPoseBoneIndex Pelvis = Find(TEXT("pelvis"));
			const FCompactPoseBoneIndex Legs[2][3] = {{Find(TEXT("thigh_l")), Find(TEXT("calf_l")), Find(TEXT("foot_l"))}, {Find(TEXT("thigh_r")), Find(TEXT("calf_r")), Find(TEXT("foot_r"))}};
			for (const auto& Leg : Legs)
			{
				if (!Pelvis.IsValid() || !Leg[0].IsValid() || !Leg[1].IsValid() || !Leg[2].IsValid())
				{
					return bDone;
				}
			}

			FCSPose<FCompactPose> Flat, Bent;
			Flat.InitPose(Output.Pose);
			Bent.InitPose(Output.Pose);
			FTransform Middle = Flat.GetComponentSpaceTransform(Pelvis);
			Middle.AddToTranslation(FVector(0, 0, Hips));
			Bent.SetComponentSpaceTransform(Pelvis, Middle);
			for (int32 K = 0; K < 2; ++K)
			{
				FTransform Thigh = Bent.GetComponentSpaceTransform(Legs[K][0]), Calf = Bent.GetComponentSpaceTransform(Legs[K][1]), Foot = Bent.GetComponentSpaceTransform(Legs[K][2]);
				const FVector Wanted = Flat.GetComponentSpaceTransform(Legs[K][2]).GetTranslation() + FVector(0, 0, Lift[K]);
				// Knees keep pointing where they point, or forwards if the leg is straight. The mannequin looks along Y.
				const FVector Knee = Calf.GetTranslation() + (Calf.GetTranslation() - (Thigh.GetTranslation() + Foot.GetTranslation()) / 2 + FVector(0, 3, 0)).GetSafeNormal() * 100;
				AnimationCore::SolveTwoBoneIK(Thigh, Calf, Foot, Knee, Wanted, false, 1, 1);
				Foot.SetRotation(FQuat::FindBetweenNormals(FVector::UpVector, Normal[K]) * Foot.GetRotation());
				Bent.SetComponentSpaceTransform(Legs[K][0], Thigh);
				Bent.SetComponentSpaceTransform(Legs[K][1], Calf);
				Bent.SetComponentSpaceTransform(Legs[K][2], Foot);
			}
			FCSPose<FCompactPose>::ConvertComponentPosesToLocalPosesSafe(Bent, Output.Pose);
			return bDone;
		}
	};
}

FAnimInstanceProxy* UTerragenWalkerAnim::CreateAnimInstanceProxy()
{
	return new FWalkerProxy(this);
}

void UTerragenWalkerAnim::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	const ACharacter* Walker = Mesh ? Cast<ACharacter>(Mesh->GetOwner()) : nullptr;
	if (!Walker || !Mesh->GetWorld())
	{
		return;
	}
	FWalkerProxy& Proxy = GetProxyOnGameThread<FWalkerProxy>();
	const FVector Up = Mesh->GetUpVector(), Floor = Mesh->GetComponentLocation();
	const bool bAir = Walker->GetCharacterMovement()->IsFalling();
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(WalkerFeet), false, Walker);
	const TCHAR* Bones[2][2] = {{TEXT("foot_l"), TEXT("ball_l")}, {TEXT("foot_r"), TEXT("ball_r")}};
	// While the body climbs, the ground under a standing foot stays where it is. So the last answer changes by as much as the body moved.
	const double Climbed = (Floor - LastFloor) | Up;
	LastFloor = Floor;
	const double Rest = FMath::Exp(-DeltaSeconds / (bAir ? 0.1 : 0.02));
	for (int32 K = 0; K < 2; ++K)
	{
		// The bones are still those of the last frame, but the body has already moved on
		const FVector Foot = (Mesh->GetSocketLocation(Bones[K][0]) + Mesh->GetSocketLocation(Bones[K][1])) / 2 - Walker->GetVelocity() * DeltaSeconds;
		const FVector Under = Foot - Up * ((Foot - Floor) | Up);
		double Lift = 0;
		FVector Normal = FVector::UpVector;
		FHitResult Hit;
		if (!bAir && CVarPlantFeet.GetValueOnGameThread() && Mesh->GetWorld()->LineTraceSingleByChannel(Hit, Under + Up * 60, Under - Up * 60, ECC_Pawn, Query) && !Hit.bStartPenetrating)
		{
			Lift = (Hit.ImpactPoint - Under) | Up;
			Normal = Mesh->GetComponentTransform().InverseTransformVectorNoScale(Hit.ImpactNormal);
		}
		const double Before = Proxy.Lift[K] - (bAir ? 0 : FMath::Clamp(Climbed, -20.0, 20.0));
		Proxy.Lift[K] = float(FMath::Clamp(FMath::Lerp(Lift, Before, Rest), -45.0, 45.0));
		Proxy.Normal[K] = FMath::Lerp(Normal, Proxy.Normal[K], Rest).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
	}
	// The hips go down far enough for the lower foot, but slowly, or they would bounce with every step
	Proxy.Hips = FMath::Lerp(FMath::Min3(Proxy.Lift[0], Proxy.Lift[1], 0.f), Proxy.Hips, FMath::Exp(-DeltaSeconds / 0.15f));
}

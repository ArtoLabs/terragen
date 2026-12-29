#pragma once

#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "TerragenWalker.generated.h"

class ATerragenPlanet;
class UAnimationAsset;
class UAnimSequenceBase;
class UBlendSpace;
class USkeletalMesh;

/**
 * A person who can walk anywhere on a planet. Used as the player when you press Play in a test level, and as a test NPC.
 * Seen from behind. Mouse to look, wheel to zoom, WASD to walk, Caps Lock to switch between walking and running, Shift to run while it is held, Space to jump.
 * The player looks like Unreal's mannequin if the project has it in Content/Characters, and is a plain cylinder without it.
 */
UCLASS()
class ATerragenWalker : public ACharacter
{
	GENERATED_BODY()

public:
	ATerragenWalker();

	/** Where a test NPC wants to walk, in world space. Length up to 1. */
	FVector Wish = FVector::ZeroVector;
	/** Seconds spent waiting for solid ground */
	float Waited = 0;
	/** Deepest its feet have been under the ground, in cm */
	float Sunk = 0;

	ATerragenPlanet* GetPlanet() const { return Planet.Get(); }
	FVector GetFeet() const;
	virtual void Tick(float DeltaSeconds) override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
	/** Runs once a frame, after everybody has moved. That is what keeps the picture steady. */
	virtual void CalcCamera(float DeltaSeconds, FMinimalViewInfo& Out) override;

private:
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Body;
	UPROPERTY()
	TObjectPtr<USkeletalMesh> Figure;
	UPROPERTY()
	TObjectPtr<UBlendSpace> Walking;
	UPROPERTY()
	TObjectPtr<UAnimSequenceBase> Falling;
	TWeakObjectPtr<ATerragenPlanet> Planet;
	bool bWaiting = true;

	/** Where the camera looks, level with the ground, and how far up or down from there in degrees */
	FVector Heading = FVector::ForwardVector;
	float Pitch = -12;
	/** Mouse movement that has not been shown yet, in degrees */
	FVector2D Turn = FVector2D::ZeroVector;
	/** Where the body faces */
	FVector Facing = FVector::ForwardVector;
	/** The point the camera follows, how far behind it is, and how far it wants to be */
	FVector Focus = FVector::ZeroVector;
	double Reach = 0;
	double Zoom = 420;
	/** Speed that the steps are made for, in cm/s */
	float Pace = 0;
	bool bRunning = false;
	bool bRunSteps = false;
	/** 0 is walking steps, 1 is running steps */
	float RunShare = 0;
	float InAir = 0;

	float Pressed(const FKey& Key) const;
	void SwitchPace() { bRunning = !bRunning; }
	void ZoomIn() { Zoom = FMath::Max(Zoom / 1.15, 150.0); }
	void ZoomOut() { Zoom = FMath::Min(Zoom * 1.15, 1500.0); }
	void Play(UAnimationAsset* Animation);
	void Animate(const FVector& Up, float DeltaSeconds);
};

UCLASS()
class ATerragenDevGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ATerragenDevGameMode();
};

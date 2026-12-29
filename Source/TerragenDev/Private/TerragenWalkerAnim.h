#pragma once

#include "Animation/AnimSingleNodeInstance.h"
#include "TerragenWalkerAnim.generated.h"

/** Plays one animation or blend space, and bends the legs so that both feet stand on uneven ground. Made for Unreal's mannequin. */
UCLASS(Transient, NotBlueprintable)
class UTerragenWalkerAnim : public UAnimSingleNodeInstance
{
	GENERATED_BODY()

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
	/** Runs once a frame, after the character has moved */
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

private:
	/** Where the flat floor of the animation was in the last frame */
	FVector LastFloor = FVector::ZeroVector;
};

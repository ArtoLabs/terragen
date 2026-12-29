#pragma once

#include "Engine/SkyLight.h"
#include "TerragenSkyLight.generated.h"

/**
 * A sky light that stays with the viewer.
 * An ordinary one lights the whole level with the sky seen from where it stands. On a planet, that would bring the light of one side to every other.
 */
UCLASS()
class TERRAGENRUNTIME_API ATerragenSkyLight : public ASkyLight
{
	GENERATED_BODY()

public:
	ATerragenSkyLight(const FObjectInitializer& Initializer);

	virtual void PostRegisterAllComponents() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
};

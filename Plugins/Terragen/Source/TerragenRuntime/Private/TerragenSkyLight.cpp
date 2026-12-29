#include "TerragenSkyLight.h"

#include "Components/SkyLightComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

ATerragenSkyLight::ATerragenSkyLight(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
	PrimaryActorTick.bCanEverTick = true;
	USkyLightComponent* Light = GetLightComponent();
	Light->SetMobility(EComponentMobility::Movable);
	Light->bRealTimeCapture = true;
	Light->bLowerHemisphereIsBlack = false;
}

void ATerragenSkyLight::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	// Unreal looks at the air in very few places unless the way through it is as long as on Earth. Here that shows as steps in the sky at dusk.
	for (const TCHAR* Name : {TEXT("r.SkyAtmosphere.DistanceToSampleCountMax"), TEXT("r.SkyAtmosphere.FastSkyLUT.DistanceToSampleCountMax")})
	{
		IConsoleVariable* Kilometres = IConsoleManager::Get().FindConsoleVariable(Name);
		if (Kilometres && (Kilometres->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
		{
			Kilometres->Set(0.5f, ECVF_SetByScalability);
		}
	}
}

void ATerragenSkyLight::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const TArray<FWorldCachedViewInfo>& Views = GetWorld()->CachedViewInfoRenderedLastFrame;
	if (Views.Num() > 0 && !Views[0].ViewToWorld.GetOrigin().Equals(GetActorLocation(), 100))
	{
		SetActorLocation(Views[0].ViewToWorld.GetOrigin());
	}
}

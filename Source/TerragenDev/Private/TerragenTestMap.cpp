#include "TerragenDevTools.h"

#if WITH_EDITOR

#include "Engine/World.h"
#include "FileHelpers.h"
#include "TerragenBuilder.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetAsset.h"

bool TerragenDev::MakeTestMap(const FString& PlanetPath, const FString& MapPath)
{
	UTerragenPlanetAsset* Asset = LoadObject<UTerragenPlanetAsset>(nullptr, *PlanetPath);
	UWorld* World = UEditorLoadingAndSavingUtils::NewBlankMap(false);
	const ATerragenPlanet* Planet = FTerragenBuilder::Place(Asset, World);
	if (!Planet)
	{
		UE_LOG(LogTerragen, Error, TEXT("Could not place %s"), *PlanetPath);
		return false;
	}
	FTerragenBuilder::AddSunAndSky(*Planet);
	FTerragenBuilder().SetPlayerStart(*Planet);
	// What the editor shows when the level opens. Otherwise it looks from the origin, which is in the ground.
	World->EditorViews[LVT_Perspective] = FLevelViewportInfo(FVector(-354, -354, 4500), FRotator(-28, 45, 0), DEFAULT_ORTHOZOOM);
	return UEditorLoadingAndSavingUtils::SaveMap(World, MapPath);
}

#endif

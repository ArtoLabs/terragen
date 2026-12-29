#pragma once

#include "Engine/DeveloperSettings.h"
#include "TerragenEditorSettings.generated.h"

class UMaterialInterface;
class UTerragenBiome;

/** Where Terragen looks for biomes and saves planets. */
UCLASS(config = Editor, defaultconfig, meta = (DisplayName = "Terragen"))
class TERRAGENEDITOR_API UTerragenEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UTerragenEditorSettings();

	/** Every folder directly inside this one is a biome. */
	UPROPERTY(EditAnywhere, config, Category = "Folders", meta = (LongPackageName))
	FDirectoryPath BiomeFolder;
	/** Finished planets are saved here. */
	UPROPERTY(EditAnywhere, config, Category = "Folders", meta = (LongPackageName))
	FDirectoryPath PlanetFolder;

	/** Used when there are no biome folders, and to fill in whatever a biome folder lacks. */
	UPROPERTY(EditAnywhere, config, Category = "Built-in")
	TArray<TSoftObjectPtr<UTerragenBiome>> BuiltInBiomes;
	/** Needs the same parameters as the one that comes with Terragen. */
	UPROPERTY(EditAnywhere, config, Category = "Built-in")
	TSoftObjectPtr<UMaterialInterface> GroundMaterial;
	UPROPERTY(EditAnywhere, config, Category = "Built-in")
	TSoftObjectPtr<UMaterialInterface> WaterMaterial;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};

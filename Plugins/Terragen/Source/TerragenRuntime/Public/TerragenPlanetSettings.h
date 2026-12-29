#pragma once

#include "Engine/DataAsset.h"
#include "TerragenPlanetSettings.generated.h"

class UTerragenBiome;

USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenBiomeShare
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biome")
	TSoftObjectPtr<UTerragenBiome> Biome;
	/** Share of the land, compared with the other biomes. 2 covers twice as much as 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biome", meta = (ClampMin = "0", ClampMax = "100"))
	float Share = 1;
};

/** Everything that decides what a planet looks like. The same settings, seed and assets always give the same planet. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenPlanetSettings
{
	GENERATED_BODY()

	/** Any whole number. Each one is a different world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet")
	int32 Seed = 1;
	/** Distance from the centre to sea level. 250 m takes about 4 minutes to jog around. Generating 2,600 m, the most, needs about 10 GB of free memory. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet", meta = (ClampMin = "50", ClampMax = "2600", ForceUnits = "m"))
	float Radius = 250;
	/** Height from the deepest sea floor to the highest peak. Expect a little less, because steep ground slumps. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet", meta = (ClampMin = "1", ClampMax = "300", ForceUnits = "m"))
	float Relief = 30;
	/** 0 is smooth hills, 1 is sharp mountains. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet", meta = (ClampMin = "0", ClampMax = "1"))
	float Ruggedness = 0.5f;
	/** How worn the land looks: wider valleys and gentler slopes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Planet", meta = (ClampMin = "0", ClampMax = "1"))
	float Erosion = 0.5f;

	/** Share of the surface under the sea. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water", meta = (ClampMin = "0", ClampMax = "0.9"))
	float WaterCoverage = 0.3f;
	/** How readily rivers form. 0 means none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water", meta = (ClampMin = "0", ClampMax = "1"))
	float Rivers = 0.5f;
	/** How many lakes there are. 0 means none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water", meta = (ClampMin = "0", ClampMax = "1"))
	float Lakes = 0.5f;

	/** Leave empty to use every biome folder in equal shares. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (TitleProperty = "Biome"))
	TArray<FTerragenBiomeShare> Biomes;
	/** Typical width of one biome area. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "20", ClampMax = "2000", ForceUnits = "m"))
	float BiomePatchSize = 150;
	/** Width of the change from one biome to the next. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "1", ClampMax = "100", ForceUnits = "m"))
	float BorderBlend = 12;
	/** 0 puts biomes anywhere, 1 puts them only where their climate fits. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0", ClampMax = "1"))
	float ClimateInfluence = 0.7f;
	/** Multiplies all vegetation. Lower it if the planet runs slowly. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0", ClampMax = "4"))
	float VegetationDensity = 1;

	/** Steepest ground people can walk on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Walking", meta = (ClampMin = "5", ClampMax = "80", Units = "deg"))
	float MaxWalkableSlope = 40;
	/** Deepest water people can wade through. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Walking", meta = (ClampMin = "0", ClampMax = "3", ForceUnits = "m"))
	float MaxWadingDepth = 0.5f;

	/** Size every ground texture is stored at: 512, 1024 or 2048. Video memory grows with the square of this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quality", meta = (ClampMin = "256", ClampMax = "2048"))
	int32 SurfaceTextureSize = 1024;
};

/** A saved set of planet settings. */
UCLASS(BlueprintType)
class TERRAGENRUNTIME_API UTerragenPlanetPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terragen", meta = (ShowOnlyInnerProperties))
	FTerragenPlanetSettings Settings;
};

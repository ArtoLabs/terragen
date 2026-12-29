#pragma once

#include "Engine/DataAsset.h"
#include "TerragenPlanetData.h"
#include "TerragenPlanetSettings.h"
#include "TerragenPlanetAsset.generated.h"

class UMaterialInterface;
class UTexture2DArray;

/** A finished planet. Made by the Terragen panel, and never changed while the game runs. */
UCLASS(BlueprintType)
class TERRAGENRUNTIME_API UTerragenPlanetAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Settings this planet was made with. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Terragen")
	FTerragenPlanetSettings Settings;
	/** Changes whenever the land changes. Store it in save games: if it no longer matches, saved cells and buildings may be out of place. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Terragen")
	FString ContentHash;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Terragen")
	FString MadeWithVersion;
	/** What the last generation found, including any warnings. */
	UPROPERTY(VisibleAnywhere, Category = "Terragen", meta = (MultiLine = true))
	FString Report;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Contents")
	TArray<TObjectPtr<UTerragenBiome>> Biomes;
	UPROPERTY(VisibleAnywhere, Category = "Contents")
	TArray<FTerragenPlantType> PlantTypes;
	UPROPERTY(VisibleAnywhere, Category = "Contents")
	TArray<FTerragenPlantType> GroundCoverTypes;
	/** Repeat size of each ground texture, in cm. */
	UPROPERTY(VisibleAnywhere, Category = "Contents")
	TArray<float> SurfaceTileSizes;
	UPROPERTY(VisibleAnywhere, Category = "Contents")
	TObjectPtr<UTexture2DArray> SurfaceColors;
	UPROPERTY(VisibleAnywhere, Category = "Contents")
	TObjectPtr<UTexture2DArray> SurfaceNormals;
	UPROPERTY(EditAnywhere, Category = "Contents")
	TObjectPtr<UMaterialInterface> GroundMaterial;
	UPROPERTY(EditAnywhere, Category = "Contents")
	TObjectPtr<UMaterialInterface> WaterMaterial;

	/** The land itself. Safe to keep and read from any thread. */
	TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe> GetData() const { return Data; }
	void SetData(TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe> InData) { Data = InData; }

	virtual void Serialize(FArchive& Ar) override;
	virtual void GetResourceSizeEx(FResourceSizeEx& Size) override;

private:
	TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe> Data;
};

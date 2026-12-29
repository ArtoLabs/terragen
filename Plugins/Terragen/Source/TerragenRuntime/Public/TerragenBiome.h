#pragma once

#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Math/Interval.h"
#include "TerragenTypes.h"
#include "TerragenBiome.generated.h"

class UMaterialInterface;
class UStaticMesh;
class UTexture2D;

/** What the red, green and blue channels of a packed texture hold. */
UENUM(BlueprintType)
enum class ETerragenPacking : uint8
{
	/** Occlusion, roughness, height (or displacement) */
	OcclusionRoughnessHeight,
	/** Occlusion, roughness, metallic. The metallic part is ignored. */
	OcclusionRoughnessMetallic,
	/** Roughness, occlusion, height */
	RoughnessOcclusionHeight,
	/** Metallic, roughness, occlusion. The metallic part is ignored. */
	MetallicRoughnessOcclusion
};

/** One kind of ground. Give it textures, or a material, or just a colour. Whatever is missing gets a sensible stand-in. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenSurface
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures")
	TSoftObjectPtr<UTexture2D> BaseColor;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures")
	TSoftObjectPtr<UTexture2D> Normal;
	/** One texture holding several greyscale maps. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures")
	TSoftObjectPtr<UTexture2D> Packed;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures")
	ETerragenPacking PackedChannels = ETerragenPacking::OcclusionRoughnessHeight;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures", AdvancedDisplay)
	TSoftObjectPtr<UTexture2D> Roughness;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures", AdvancedDisplay)
	TSoftObjectPtr<UTexture2D> Occlusion;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures", AdvancedDisplay)
	TSoftObjectPtr<UTexture2D> Height;
	/** Tick for normal maps made for OpenGL (green points up). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures", AdvancedDisplay)
	bool bFlipNormalGreen = false;

	/** Used when there is no base colour texture. Terragen renders it to textures once, in the editor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Material")
	TSoftObjectPtr<UMaterialInterface> Material;

	/** Used when there is no texture and no material. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	FLinearColor PlainColor = FLinearColor(0.32f, 0.33f, 0.2f);
	/** How much ground one repeat of the texture covers, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look", meta = (ClampMin = "0.1", ClampMax = "50", ForceUnits = "m"))
	float TileSize = 2.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look")
	FLinearColor Tint = FLinearColor::White;
	/** 0 is grey, 1 leaves the texture as it is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look", meta = (ClampMin = "0", ClampMax = "2"))
	float Saturation = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look", meta = (ClampMin = "0", ClampMax = "4"))
	float Brightness = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look", meta = (ClampMin = "0", ClampMax = "3"))
	float NormalStrength = 1;
	/** Lifts roughness to at least this much. Higher is more matte. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Look", meta = (ClampMin = "0", ClampMax = "1"))
	float MinRoughness = 0.6f;

	bool HasSource() const { return !BaseColor.IsNull() || !Material.IsNull(); }
};

/** One mesh a biome scatters. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenScatter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	TSoftObjectPtr<UStaticMesh> Mesh;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	bool bEnabled = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	ETerragenLayer Layer = ETerragenLayer::Tall;
	/** How common this mesh is compared with the others in its layer. 2 is twice as common as 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter", meta = (ClampMin = "0", ClampMax = "100"))
	float Share = 1;
	/** Closest another item of the same layer may stand, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter", meta = (ClampMin = "0", ClampMax = "50", ForceUnits = "m"))
	float Spacing = 3;
	/** Random size range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Scatter")
	FFloatInterval Scale = FFloatInterval(0.8f, 1.2f);

	/** Ground steepness it accepts, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Where")
	FFloatInterval Slope = FFloatInterval(0, 35);
	/** Height above sea level it accepts, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Where")
	FFloatInterval Altitude = FFloatInterval(-1000, 10000);
	/** Distance from water it accepts, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Where")
	FFloatInterval ShoreDistance = FFloatInterval(1.5f, 100000);
	/** 0 spreads items evenly, 1 gathers them in groups with clearings between. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Where", meta = (ClampMin = "0", ClampMax = "1"))
	float Clumping = 0.4f;

	/** 0 leans with the ground, 1 stands straight up from the planet. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement", meta = (ClampMin = "0", ClampMax = "1"))
	float Upright = 1;
	/** How far to sink it into the ground, in cm, to hide its base on slopes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement", meta = (Units = "cm"))
	float Sink = 5;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	bool bBlocksWalking = true;
	/** Radius of ground it blocks, in metres at normal size. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement", meta = (ClampMin = "0", ClampMax = "50", ForceUnits = "m", EditCondition = "bBlocksWalking"))
	float BlockRadius = 0.5f;
	/** Uses the mesh's own collision near the player and other streaming sources. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	bool bCollision = true;

	/** In metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "5", ClampMax = "5000", ForceUnits = "m"))
	float DrawDistance = 400;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance")
	bool bCastShadow = true;
	/** Skips the heaviest detail levels of the mesh without changing the mesh itself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "0", ClampMax = "7"))
	int32 FirstDetailLevel = 0;
};

/**
 * One kind of environment. Terragen makes and updates these from biome folders, and every value can be changed by hand.
 * Rescanning a folder adds new assets and removes deleted ones, but never changes values you have set.
 */
UCLASS(BlueprintType)
class TERRAGENRUNTIME_API UTerragenBiome : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Shown in the Terragen panel and the report. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Biome")
	FText DisplayName;
	/** Lets other plugins recognise the biome. Optional. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Biome")
	FGameplayTag Tag;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Biome")
	FLinearColor MapColor = FLinearColor(0.3f, 0.4f, 0.2f);

	/** 0 is the coldest place on the planet, 1 the warmest. High ground and the poles are cold. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Climate", meta = (UIMin = "0", UIMax = "1"))
	FFloatInterval Temperature = FFloatInterval(0, 1);
	/** 0 is driest, 1 wettest. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Climate", meta = (UIMin = "0", UIMax = "1"))
	FFloatInterval Moisture = FFloatInterval(0, 1);
	/** Effort needed to walk here. 1 is normal, 2 is twice as hard. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Climate", meta = (ClampMin = "0.5", ClampMax = "5"))
	float WalkingEffort = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surfaces")
	FTerragenSurface Ground;
	/** Steep ground. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surfaces")
	FTerragenSurface Cliff;
	/** Beside and under water. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Surfaces")
	FTerragenSurface Shore;

	/** Trees per 100 square metres. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vegetation", meta = (ClampMin = "0", ClampMax = "100"))
	float Trees = 1.5f;
	/** Bushes per 100 square metres. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vegetation", meta = (ClampMin = "0", ClampMax = "200"))
	float Bushes = 4;
	/** Rocks per 100 square metres. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vegetation", meta = (ClampMin = "0", ClampMax = "100"))
	float Rocks = 0.5f;
	/** Grass and small plants per 100 square metres. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vegetation", meta = (ClampMin = "0", ClampMax = "2000"))
	float GroundCover = 200;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vegetation", meta = (TitleProperty = "Mesh"))
	TArray<FTerragenScatter> Scatter;

	/** More folders to take assets from, for packs that must stay where they are. */
	UPROPERTY(EditAnywhere, Category = "Folders", meta = (LongPackageName))
	TArray<FDirectoryPath> LinkedFolders;

	float DensityOf(ETerragenLayer Layer) const
	{
		switch (Layer)
		{
		case ETerragenLayer::Tall: return Trees;
		case ETerragenLayer::WaistHigh: return Bushes;
		case ETerragenLayer::Rock: return Rocks;
		default: return GroundCover;
		}
	}
};

#pragma once

#include "CoreMinimal.h"
#include "TerragenGrid.h"
#include "TerragenTypes.generated.h"

class UStaticMesh;
class UTerragenBiome;

TERRAGENRUNTIME_API DECLARE_LOG_CATEGORY_EXTERN(LogTerragen, Log, All);

/** What kind of thing a biome scatters. */
UENUM(BlueprintType)
enum class ETerragenLayer : uint8
{
	/** Trees */
	Tall,
	/** Bushes, ferns, saplings */
	WaistHigh,
	/** Grass and small plants. Drawn near the camera only, never saved, never blocks walking. */
	GroundCover,
	/** Rocks, logs, stumps */
	Rock
};

/** Why a cell can or cannot be walked on. */
UENUM(BlueprintType, meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class ETerragenWalkFlags : uint8
{
	None = 0 UMETA(Hidden),
	TooSteep = 1,
	DeepWater = 2,
	ShallowWater = 4,
	Shore = 8,
	/** A tree or rock that ClearVegetation can remove. */
	BlockedByVegetation = 16,
	/** A pocket of ground too small to be useful. */
	Isolated = 32
};
ENUM_CLASS_FLAGS(ETerragenWalkFlags);

/** One cell of the walking map. */
struct FTerragenWalkCell
{
	static constexpr uint8 BlockMask = uint8(ETerragenWalkFlags::TooSteep) | uint8(ETerragenWalkFlags::DeepWater) | uint8(ETerragenWalkFlags::BlockedByVegetation) | uint8(ETerragenWalkFlags::Isolated);

	uint8 Flags = BlockMask;
	/** 10 is flat, open ground. Twice the number takes twice the effort. */
	uint8 Cost = 0;
	/** Two cells can only reach each other on foot if their regions match. 0 means the cell itself is not walkable ground. */
	uint16 Region = 0;

	bool Has(ETerragenWalkFlags Flag) const { return (Flags & uint8(Flag)) != 0; }
	bool IsWalkable() const { return (Flags & BlockMask) == 0; }
};

/** Everything Terragen knows about one place on a planet. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenSurfaceSample
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	bool bValid = false;

	/** Ground position in the world. Under water this is the bed, not the water surface. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FVector Position = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FVector Normal = FVector::UpVector;

	/** Away from the planet's centre. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FVector Up = FVector::UpVector;

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float SlopeDegrees = 0;

	/** Height of the ground above sea level, in cm. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float Altitude = 0;

	/** Position in the planet's biome list, or -1 on the sea floor. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	int32 BiomeIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	TObjectPtr<UTerragenBiome> Biome = nullptr;

	/** Depth of water over the ground in cm. 0 on dry land. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float WaterDepth = 0;

	/** Direction a river flows here. Zero away from rivers. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FVector FlowDirection = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FTerragenCellId Cell;

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	bool bWalkable = false;

	UPROPERTY(BlueprintReadOnly, Category = "Terragen", meta = (Bitmask, BitmaskEnum = "/Script/TerragenRuntime.ETerragenWalkFlags"))
	int32 WalkFlags = 0;

	/** Two places can only reach each other on foot if these match. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	int32 Region = 0;
};

/** A rectangle on the ground, such as the plan of a building. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenFootprint
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terragen")
	FVector Center = FVector::ZeroVector;

	/** Direction the rectangle's length points in. Only the part along the ground counts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terragen")
	FVector Heading = FVector::ForwardVector;

	/** Length and width in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terragen")
	FVector2D Size = FVector2D(500, 500);
};

/** What a building needs to know about its site. Heights are in cm above sea level. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenSiteReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	bool bValid = false;
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float LowestGround = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float HighestGround = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float SteepestSlopeDegrees = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float DeepestWater = 0;
	/** IDs of trees, bushes and rocks standing on the site. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	TArray<int32> Vegetation;
};

USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenRiverPoint
{
	GENERATED_BODY()

	/** On the water surface, in cm from the planet's centre, before the planet actor's own position and rotation. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FVector3f Position = FVector3f::ZeroVector;
	/** In cm. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float Width = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float Depth = 0;

	friend FArchive& operator<<(FArchive& Ar, FTerragenRiverPoint& P) { return Ar << P.Position << P.Width << P.Depth; }
};

/** One river, from its source down to where it ends. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenRiver
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	TArray<FTerragenRiverPoint> Points;
	/** The larger river this one joins, or -1. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	int32 JoinsRiver = INDEX_NONE;
	/** The lake this river ends in, or -1. If both are -1 it reaches the sea. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	int32 EndsInLake = INDEX_NONE;
	/** The lake this river flows out of, or -1. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	int32 LeavesLake = INDEX_NONE;
	/** Land that drains into it, in square metres. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float Catchment = 0;

	friend FArchive& operator<<(FArchive& Ar, FTerragenRiver& R) { return Ar << R.Points << R.JoinsRiver << R.EndsInLake << R.LeavesLake << R.Catchment; }
};

USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenLake
{
	GENERATED_BODY()

	/** Direction from the planet's centre to a point on the lake. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	FVector3f Direction = FVector3f::ZeroVector;
	/** Water surface above sea level, in cm. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float Altitude = 0;
	/** In square metres. */
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	float Area = 0;

	friend FArchive& operator<<(FArchive& Ar, FTerragenLake& L) { return Ar << L.Direction << L.Altitude << L.Area; }
};

USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenRiverNetwork
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	TArray<FTerragenRiver> Rivers;
	UPROPERTY(BlueprintReadOnly, Category = "Terragen")
	TArray<FTerragenLake> Lakes;
};

/** One kind of mesh a planet scatters, with everything needed to show it. Made from the biomes during generation. */
USTRUCT()
struct TERRAGENRUNTIME_API FTerragenPlantType
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	TObjectPtr<UStaticMesh> Mesh = nullptr;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	int32 Biome = 0;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	ETerragenLayer Layer = ETerragenLayer::Tall;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float MinScale = 1;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float MaxScale = 1;
	/** 0 leans with the ground, 1 stands straight up. */
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float Upright = 1;
	/** How far to sink into the ground, in cm at scale 1. */
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float Sink = 0;
	/** In cm at scale 1. 0 if it does not block walking. */
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float BlockRadius = 0;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	bool bCollision = false;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	bool bCastShadow = true;
	/** In cm. */
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float DrawDistance = 0;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	int32 FirstDetailLevel = 0;
	/** Its far detail levels are pictures that turn to the camera. They do that the same way wind moves leaves, so it stays on at any distance. */
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	bool bFacesCamera = false;

	// Used by ground cover only, because it is placed while the game runs
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float PerSquareMetre = 0;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float MaxSlope = 90;
	UPROPERTY(VisibleAnywhere, Category = "Terragen")
	float Clumping = 0;

	float ScaleOf(uint8 Packed) const { return FMath::Lerp(MinScale, MaxScale, Packed / 255.f); }
};

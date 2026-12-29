#pragma once

#include "TerragenTypes.h"

/** One tree, bush or rock. Its ID is its position in the planet's list, which never changes. */
struct FTerragenItem
{
	/** Position inside the leaf tile, 0 to 65535 across it. */
	uint16 U = 0;
	uint16 V = 0;
	uint8 Yaw = 0;
	uint8 Scale = 0;
	/** Position in the planet asset's PlantTypes. */
	uint16 Type = 0;

	friend FArchive& operator<<(FArchive& Ar, FTerragenItem& I) { return Ar << I.U << I.V << I.Yaw << I.Scale << I.Type; }
};
static_assert(sizeof(FTerragenItem) == 8);

/** The walking map cells of one leaf tile. */
struct FTerragenWalkChunk
{
	static constexpr int32 Size = FTerragenGrid::TileCells * FTerragenGrid::TileCells;
	uint8 Flags[Size];
	uint8 Cost[Size];
	uint16 Region[Size];
};

/** Ground surfaces of one tile, compressed. */
struct TERRAGENRUNTIME_API FTerragenTileSurfaces
{
	static constexpr int32 MaxSurfaces = 8;
	static constexpr int32 NumWeights = FTerragenGrid::TileVerts * FTerragenGrid::TileVerts;

	uint8 Count = 0;
	/** Slices of the planet's ground texture arrays. */
	uint8 Ids[MaxSurfaces] = {};
	/** Count planes of NumWeights bytes. */
	TArray<uint8> Packed;

	void Pack(TConstArrayView<uint8> Planes);
	bool Unpack(TArray<uint8>& OutPlanes) const;
	friend FArchive& operator<<(FArchive& Ar, FTerragenTileSurfaces& T)
	{
		Ar << T.Count;
		Ar.Serialize(T.Ids, sizeof(T.Ids));
		T.Packed.BulkSerialize(Ar);
		return Ar;
	}
};

/** Ground under one direction from the planet's centre. Lengths in cm. */
struct FTerragenHit
{
	int32 Face = 0;
	int32 X = 0;
	int32 Y = 0;
	/** Above sea level. */
	float Altitude = 0;
	/** Above sea level. Only meaningful if bNearWater is set. */
	float WaterAltitude = 0;
	/** Water covers this point. */
	bool bWater = false;
	/** Water covers this point or lies within a few metres. */
	bool bNearWater = false;
	FVector Normal = FVector::UpVector;
};

/** Per-planet data that other plugins read from worker threads. Never changes once published. */
class TERRAGENRUNTIME_API FTerragenWalkMap
{
public:
	FTerragenGrid Grid;
	TArray<TSharedPtr<const FTerragenWalkChunk, ESPMode::ThreadSafe>> Chunks;
	/** Goes up by one every time the map changes. */
	uint32 Version = 0;

	FTerragenWalkCell Get(int32 Cell) const
	{
		int32 Face, X, Y;
		Grid.SplitCell(Cell, Face, X, Y);
		const FTerragenWalkChunk& C = *Chunks[Grid.LeafOfCell(Face, X, Y)];
		const int32 I = ((Y & 63) << 6) + (X & 63);
		FTerragenWalkCell Out;
		Out.Flags = C.Flags[I];
		Out.Cost = C.Cost[I];
		Out.Region = C.Region[I];
		return Out;
	}
	bool IsWalkable(int32 Cell) const { return Get(Cell).IsWalkable(); }
};

/**
 * A baked planet as plain data: no engine objects, safe to read from any thread, never changed after loading.
 * Positions are in cm from the planet's centre, before the planet actor's own position and rotation.
 */
class TERRAGENRUNTIME_API FTerragenPlanetData
{
public:
	static constexpr uint16 NoWater = MAX_uint16;
	static constexpr uint8 NoBiome = MAX_uint8;

	FTerragenGrid Grid;
	int32 Seed = 0;
	/** cm above sea level = HeightBase + stored value * HeightStep */
	float HeightBase = 0;
	float HeightStep = 1;
	/** Lowest land or water surface, and highest ground, in cm above sea level. */
	float LowestSurface = 0;
	float HighestGround = 0;

	/** One value per vertex. */
	TArray<uint16> Heights;
	TArray<uint16> Water;
	/** One value per cell. */
	TArray<uint8> CellBiome;
	/** Direction of river flow inside the face, 1 to 255 for a full turn. 0 where nothing flows. */
	TArray<uint8> CellFlow;
	/** One per leaf tile. */
	TArray<TSharedPtr<const FTerragenWalkChunk, ESPMode::ThreadSafe>> Walk;
	/** One per tile of every level. */
	TArray<FTerragenTileSurfaces> Surfaces;
	/** Trees, bushes and rocks, sorted by leaf tile. TileItems has one more entry than there are leaf tiles. */
	TArray<FTerragenItem> Items;
	TArray<int32> TileItems;
	TArray<FTerragenRiver> Rivers;
	TArray<FTerragenLake> Lakes;

	void Serialize(FArchive& Ar);
	uint64 ComputeHash() const;
	SIZE_T GetAllocatedSize() const;

	float DecodeHeight(uint16 Value) const { return HeightBase + Value * HeightStep; }
	float VertAltitude(int32 Vert) const { return DecodeHeight(Heights[Vert]); }
	FVector VertPosition(int32 Face, int32 X, int32 Y) const
	{
		return Grid.VertDir(Face, X, Y) * (Grid.Radius + VertAltitude(Grid.VertIndex(Face, X, Y)));
	}
	/** Smooth normal at a vertex, measured over Step vertices. */
	FVector VertNormal(int32 Face, int32 X, int32 Y, int32 Step = 1) const;
	/** Exactly the height of the drawn and collision surface. */
	FTerragenHit Sample(const FVector& Dir, bool bWithNormal = true) const;

	/** Leaf tile an item stands on. */
	int32 TileOfItem(int32 Item) const;
	FVector ItemDir(const FTerragenItem& Item, int32 LeafTile) const;
	FVector ItemDir(int32 Item, int32 LeafTile) const { return ItemDir(Items[Item], LeafTile); }
	FTransform ItemTransform(int32 Item, int32 LeafTile, const FTerragenPlantType& Type) const;
	/** Cells an item stops people walking through. */
	void BlockedCells(int32 Item, int32 LeafTile, const FTerragenPlantType& Type, TArray<int32>& Out) const;

	/** Stands a mesh on the ground. Yaw is in turns. */
	FTransform Place(const FVector& Dir, float Yaw, float Scale, const FTerragenPlantType& Type) const;
};

/** Repeatable random numbers from whole numbers. */
namespace TerragenHash
{
	inline uint32 Mix(uint32 H)
	{
		H ^= H >> 16;
		H *= 0x7feb352d;
		H ^= H >> 15;
		H *= 0x846ca68b;
		return H ^ (H >> 16);
	}
	inline uint32 Of(uint32 A, uint32 B, uint32 C = 0, uint32 D = 0)
	{
		return Mix(A * 0x9e3779b1u + Mix(B * 0x85ebca77u + Mix(C * 0xc2b2ae3du + Mix(D + 0x27d4eb2fu))));
	}
	/** 0 up to but not including 1 */
	inline float Unit(uint32 H) { return (H >> 8) * (1.f / 16777216.f); }
	/** Smooth 3D noise, roughly -1 to 1. */
	TERRAGENRUNTIME_API float Noise(const FVector& P, uint32 Seed);
}

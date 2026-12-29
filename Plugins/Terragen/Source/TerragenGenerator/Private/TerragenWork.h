#pragma once

#include "Async/ParallelFor.h"
#include "TerragenGenerator.h"

/** Numbers passed between generation stages. Lengths here are in metres, unlike the finished planet. */
struct FTerragenWork
{
	static constexpr float Dry = -1e9f;

	struct FLake
	{
		float Level = 0;
		float Area = 0;
		TArray<int32> Cells;
	};
	struct FRiverPoint
	{
		FVector3f Dir;
		float Water = 0;
		float Width = 0;
		float Depth = 0;
	};
	struct FRiver
	{
		TArray<FRiverPoint> Points;
		int32 Joins = INDEX_NONE;
		int32 EndsInLake = INDEX_NONE;
		int32 LeavesLake = INDEX_NONE;
		float Catchment = 0;
	};
	/** How water runs over a set of cells. */
	struct FDrainage
	{
		/** Height once every hollow is full to the brim. */
		TArray<float> Filled;
		/** The cell each cell drains into, or -1 at the sea. */
		TArray<int32> Receiver;
		/** Every cell, each after the one it drains into. */
		TArray<int32> Order;
	};

	const FTerragenGeneratorInput& In;
	const FTerragenPlanetSettings& Set;
	FTerragenGrid Grid;
	uint32 Seed;
	float RadiusM;

	// One value per cell
	TArray<FVector3f> Dirs;
	TArray<float> Height;
	TArray<uint8> Sea;
	TArray<int32> LakeOf;
	TArray<float> Catchment;
	/** Distance to the nearest water's edge. Negative in water. */
	TArray<float> ShoreDistance;
	TArray<uint8> Flow;
	TArray<uint8> Biome;
	/** One array per biome, 0 to 1 per cell. */
	TArray<TArray<float>> BiomeBlend;
	/** Steepest part of the cell, in degrees. */
	TArray<float> Slope;
	/** Water over the middle of the cell. */
	TArray<float> Depth;
	TArray<uint8> WalkFlags;
	TArray<uint8> WalkCost;
	TArray<int32> Region;

	// One value per vertex
	TArray<float> VertHeight;
	TArray<float> VertWater;

	TArray<FLake> Lakes;
	TArray<FRiver> Rivers;
	bool bHasSea = true;
	/** How many lakes the settings ask for */
	int32 WantedLakes = 0;
	float HighestLand = 1;

	explicit FTerragenWork(const FTerragenGeneratorInput& Input);

	// Stages, in order
	void MakeLand(FTerragenProgress Progress, bool& bGo);
	void MakeLakesAndRivers();
	void MakeVertices();
	/** Measures slope and water on the finished ground. */
	void MeasureCells(const FTerragenPlanetData& Out);
	void MakeBiomes();
	/** Returns the share of dry land in the largest region. */
	float MakeWalkMap();
	void PlacePlants(FTerragenPlanetData& Out, TArray<FString>& Facts);
	void MakeSurfaces(FTerragenPlanetData& Out) const;

	// Shared tools
	static TArray<FVector3f> CellDirs(const FTerragenGrid& G);
	static void Drain(const FTerragenGrid& G, const TArray<FVector3f>& D, const TArray<float>& H, const TArray<uint8>& Base, uint32 Seed, FDrainage& Out);
	/** For each cell, the nearest seed cell and the distance to it, looking no further than Reach. */
	void Nearest(const TArray<int32>& Seeds, float Reach, TArray<int32>& OutSeed, TArray<float>& OutDistance) const;
	/** Like Nearest, but seeds carry a value and Metric decides how near they are. */
	void Spread(const TArray<TPair<int32, int32>>& Seeds, float Reach, TFunctionRef<float(int32 Cell, int32 Value)> Metric, TArray<int32>& OutValue, TArray<float>& OutDistance) const;
	void Blur(TArray<float>& Field, int32 Passes) const;
	/** Marks connected groups of cells for which Same is true. Returns the size of each group. */
	int32 Group(TFunctionRef<bool(int32 A, int32 B)> Same, TArray<int32>& OutGroup, TArray<int32>& OutSizes) const;

	float Noise(const FVector3f& Dir, float FeatureSize, uint32 Channel) const
	{
		return TerragenHash::Noise(FVector(Dir) * (RadiusM / FeatureSize) + FVector(17.3, 5.1, 9.7), Seed * 131 + Channel);
	}
	/** Several sizes of noise added together, roughly -1 to 1. */
	float Fractal(const FVector3f& Dir, float FeatureSize, int32 Octaves, uint32 Channel) const
	{
		float Sum = 0, Total = 0, Strength = 1;
		for (int32 I = 0; I < Octaves; ++I)
		{
			Sum += Noise(Dir, FeatureSize, Channel + I * 7) * Strength;
			Total += Strength;
			Strength *= 0.5f;
			FeatureSize *= 0.49f;
		}
		return Sum / Total * 1.5f;
	}
	/** Sharp ridges, 0 to 1. */
	float Ridges(const FVector3f& Dir, float FeatureSize, int32 Octaves, uint32 Channel) const
	{
		float Sum = 0, Total = 0, Strength = 1, Carry = 1;
		for (int32 I = 0; I < Octaves; ++I)
		{
			float R = 1 - FMath::Abs(Noise(Dir, FeatureSize, Channel + I * 7)) * 1.6f;
			R = FMath::Square(FMath::Max(R, 0.f)) * Carry;
			Carry = FMath::Clamp(R * 1.8f, 0.f, 1.f);
			Sum += R * Strength;
			Total += Strength;
			Strength *= 0.5f;
			FeatureSize *= 0.47f;
		}
		return Sum / Total;
	}
	/** Straight line between two cells. */
	float CellGap(int32 A, int32 B) const { return FVector3f::Dist(Dirs[A], Dirs[B]) * RadiusM; }
	int32 CellAt(const FVector3f& Dir) const { return Grid.CellAtDir(FVector(Dir)); }
	float VertAverage(const TArray<float>& Field, int32 Face, int32 X, int32 Y) const
	{
		int32 Cells[4];
		const int32 Count = Grid.GetVertCells(Face, X, Y, Cells);
		float Sum = 0;
		for (int32 K = 0; K < Count; ++K)
		{
			Sum += Field[Cells[K]];
		}
		return Sum / Count;
	}
	void MeasureShore(TFunctionRef<bool(int32 Cell)> IsWet);
	template <typename F>
	void Each(int32 Count, F&& Body) const
	{
		constexpr int32 Batch = 4096;
		ParallelFor((Count + Batch - 1) / Batch, [&](int32 B)
		{
			const int32 End = FMath::Min(Count, (B + 1) * Batch);
			for (int32 I = B * Batch; I < End; ++I)
			{
				Body(I);
			}
		});
	}
};

inline float SmoothStep01(float From, float To, float X)
{
	const float T = FMath::Clamp((X - From) / (To - From), 0.f, 1.f);
	return T * T * (3 - 2 * T);
}

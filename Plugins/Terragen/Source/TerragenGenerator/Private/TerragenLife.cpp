// Climate, biomes, ground surfaces, walking map and vegetation

#include "TerragenWork.h"

#include "Algo/Sort.h"

void FTerragenWork::MeasureCells(const FTerragenPlanetData& Out)
{
	const int32 Num = Dirs.Num();
	Slope.SetNumUninitialized(Num);
	Depth.SetNumUninitialized(Num);
	Each(Num, [&](int32 I)
	{
		int32 F, X, Y;
		Grid.SplitCell(I, F, X, Y);
		const FVector A = Out.VertPosition(F, X, Y), B = Out.VertPosition(F, X + 1, Y), C = Out.VertPosition(F, X, Y + 1), D = Out.VertPosition(F, X + 1, Y + 1);
		const FVector Up(Dirs[I]);
		const double Flat = FMath::Min(((B - A) ^ (D - A)).GetSafeNormal() | Up, ((D - A) ^ (C - A)).GetSafeNormal() | Up);
		Slope[I] = float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Flat, -1.0, 1.0))));
		// The middle of a cell lies on the edge its two triangles share
		const int32 VA = Grid.VertIndex(F, X, Y), VD = Grid.VertIndex(F, X + 1, Y + 1);
		Height[I] = (Out.VertAltitude(VA) + Out.VertAltitude(VD)) / 200;
		const bool bWater = Out.Water[VA] != FTerragenPlanetData::NoWater && Out.Water[VD] != FTerragenPlanetData::NoWater;
		Depth[I] = bWater ? FMath::Max((Out.DecodeHeight(Out.Water[VA]) + Out.DecodeHeight(Out.Water[VD])) / 200 - Height[I], 0.f) : 0;
	});
	MeasureShore([this](int32 I) { return Depth[I] > 0; });
}

void FTerragenWork::MakeBiomes()
{
	const int32 Num = Dirs.Num(), NumBiomes = In.Biomes.Num();
	Biome.Init(FTerragenPlanetData::NoBiome, Num);
	TArray<int32> Land;
	for (int32 I = 0; I < Num; ++I)
	{
		if (!Sea[I])
		{
			Land.Add(I);
		}
	}
	if (Land.IsEmpty())
	{
		return;
	}

	// ---- Climate, spread evenly from 0 to 1 so that ranges mean the same on every planet
	const auto SpreadEvenly = [&Land](TArray<float>& Field)
	{
		float Low = MAX_flt, High = -MAX_flt;
		for (const int32 I : Land)
		{
			Low = FMath::Min(Low, Field[I]);
			High = FMath::Max(High, Field[I]);
		}
		TArray<int32> Bins;
		Bins.SetNumZeroed(4096);
		const auto BinOf = [&](float V) { return FMath::Clamp(int32((V - Low) / FMath::Max(High - Low, 1e-6f) * 4095), 0, 4095); };
		for (const int32 I : Land)
		{
			++Bins[BinOf(Field[I])];
		}
		int32 Sum = 0;
		for (int32& Bin : Bins)
		{
			Sum += Bin;
			Bin = Sum;
		}
		for (const int32 I : Land)
		{
			Field[I] = float(Bins[BinOf(Field[I])]) / Land.Num();
		}
	};
	TArray<float> Warmth, Wetness;
	Warmth.SetNumUninitialized(Num);
	Wetness.SetNumUninitialized(Num);
	Each(Num, [&](int32 I)
	{
		const float High = FMath::Max(Height[I], 0.f) / HighestLand;
		Warmth[I] = 1 - 0.5f * FMath::Pow(FMath::Abs(Dirs[I].Z), 1.6f) - 0.85f * High + 0.12f * Noise(Dirs[I], 110, 950);
		Wetness[I] = 0.5f * FMath::Exp(-FMath::Max(ShoreDistance[I], 0.f) / 45) + 0.3f * Fractal(Dirs[I], 260, 3, 960) - 0.15f * High;
	});
	SpreadEvenly(Warmth);
	SpreadEvenly(Wetness);

	// ---- Score every biome everywhere, then nudge the scores until the shares come out right
	TArray<TArray<float>> Score;
	Score.SetNum(NumBiomes);
	const float Climate = Set.ClimateInfluence;
	for (int32 B = 0; B < NumBiomes; ++B)
	{
		const FTerragenGeneratorBiome& Rules = In.Biomes[B];
		const auto Miss = [](const FFloatInterval& Range, float V) { return FMath::Max3(Range.Min - V, V - Range.Max, 0.f); };
		// Even inside its range a biome is happiest near the middle, which keeps neighbours in order
		const auto Off = [](const FFloatInterval& Range, float V) { return FMath::Abs(V - (Range.Min + Range.Max) / 2); };
		Score[B].SetNumUninitialized(Num);
		Each(Num, [&](int32 I)
		{
			const float Fit = -3.f * (Miss(Rules.Temperature, Warmth[I]) + Miss(Rules.Moisture, Wetness[I])) - 0.5f * (Off(Rules.Temperature, Warmth[I]) + 0.5f * Off(Rules.Moisture, Wetness[I]));
			Score[B][I] = Climate * Fit + (1.05f - 0.8f * Climate) * 0.8f * Fractal(Dirs[I], Set.BiomePatchSize, 4, 1000 + B * 40);
		});
	}
	double ShareSum = 0;
	for (const FTerragenGeneratorBiome& B : In.Biomes)
	{
		ShareSum += B.Share;
	}
	TArray<float> Area;
	Area.SetNumUninitialized(Num);
	double LandArea = 0;
	Each(Num, [&](int32 I)
	{
		int32 F, X, Y;
		Grid.SplitCell(I, F, X, Y);
		Area[I] = float(Grid.CellArea(X, Y));
	});
	for (const int32 I : Land)
	{
		LandArea += Area[I];
	}
	TArray<double> Nudge, Share;
	Nudge.SetNumZeroed(NumBiomes);
	const auto Pick = [&](int32 I)
	{
		int32 Best = 0;
		for (int32 B = 1; B < NumBiomes; ++B)
		{
			Best = Score[B][I] + Nudge[B] > Score[Best][I] + Nudge[Best] ? B : Best;
		}
		return Best;
	};
	const int32 Skip = FMath::Max(1, Land.Num() / 60000);
	TArray<double> Aim;
	for (const FTerragenGeneratorBiome& B : In.Biomes)
	{
		Aim.Add(B.Share / ShareSum);
	}
	const float SmallestPatch = FMath::Square(Set.BiomePatchSize * 0.2f);
	for (int32 Round = 0; Round < 4; ++Round)
	{
		for (int32 Step = 0; Step < 160 && NumBiomes > 1; ++Step)
		{
			Share.Init(0, NumBiomes);
			double Sum = 0;
			for (int32 K = 0; K < Land.Num(); K += Skip)
			{
				Share[Pick(Land[K])] += Area[Land[K]];
				Sum += Area[Land[K]];
			}
			for (int32 B = 0; B < NumBiomes; ++B)
			{
				Nudge[B] += (Aim[B] - Share[B] / Sum) * 0.8 / (1 + Step * 0.04);
			}
		}
		Each(Land.Num(), [&](int32 K) { Biome[Land[K]] = uint8(Pick(Land[K])); });

		// Hand patches that are too small to notice to the biome around them
		TArray<int32> Groups, Sizes;
		Group([this](int32 A, int32 B) { return Biome[A] == Biome[B]; }, Groups, Sizes);
		TMap<int32, TArray<int32>> Around;
		const float MeanArea = float(LandArea / Land.Num());
		for (const int32 I : Land)
		{
			if (Sizes[Groups[I]] * MeanArea < SmallestPatch)
			{
				TArray<int32>& Counts = Around.FindOrAdd(Groups[I]);
				Counts.SetNumZeroed(NumBiomes);
				int32 Near[8];
				Grid.GetNeighbours(I, Near);
				for (int32 K = 0; K < 4; ++K)
				{
					if (Groups[Near[K]] != Groups[I] && Biome[Near[K]] != FTerragenPlanetData::NoBiome)
					{
						++Counts[Biome[Near[K]]];
					}
				}
			}
		}
		for (const int32 I : Land)
		{
			if (const TArray<int32>* Counts = Around.Find(Groups[I]))
			{
				int32 Best = INDEX_NONE;
				for (int32 B = 0; B < NumBiomes; ++B)
				{
					Best = (*Counts)[B] > 0 && (Best == INDEX_NONE || (*Counts)[B] > (*Counts)[Best]) ? B : Best;
				}
				Biome[I] = Best == INDEX_NONE ? Biome[I] : uint8(Best);
			}
		}
		Share.Init(0, NumBiomes);
		for (const int32 I : Land)
		{
			Share[Biome[I]] += Area[I] / LandArea;
		}
		double Worst = 0;
		for (int32 B = 0; B < NumBiomes; ++B)
		{
			const double Wanted = In.Biomes[B].Share / ShareSum;
			Worst = FMath::Max(Worst, FMath::Abs(Share[B] - Wanted));
			// Aim off by as much as the tidying changed things
			Aim[B] = FMath::Clamp(Aim[B] + Wanted - Share[B], 0.0, 1.0);
		}
		if (Worst < 0.01)
		{
			break;
		}
	}

	// ---- Soft borders. The sea floor takes the biome of the nearest coast.
	TArray<TPair<int32, int32>> Seeds;
	for (const int32 I : Land)
	{
		Seeds.Add({I, Biome[I]});
	}
	TArray<int32> Everywhere;
	{
		TArray<float> Unused;
		TArray<int32> From;
		TArray<int32> Edge;
		for (const int32 I : Land)
		{
			int32 Near[8];
			const int32 Count = Grid.GetNeighbours(I, Near);
			for (int32 K = 0; K < Count; ++K)
			{
				if (Sea[Near[K]])
				{
					Edge.Add(I);
					break;
				}
			}
		}
		Nearest(Edge, MAX_flt, From, Unused);
		Everywhere.SetNumUninitialized(Num);
		Each(Num, [&](int32 I) { Everywhere[I] = !Sea[I] ? Biome[I] : From[I] != INDEX_NONE ? Biome[From[I]] : 0; });
	}
	const float CellWidth = FMath::Sqrt(float(LandArea / Land.Num()));
	const int32 Passes = FMath::Clamp(FMath::RoundToInt32(FMath::Square(Set.BorderBlend / 2.5f / CellWidth) * 1.5f), 1, 400);
	BiomeBlend.SetNum(NumBiomes);
	for (int32 B = 0; B < NumBiomes; ++B)
	{
		BiomeBlend[B].SetNumUninitialized(Num);
		Each(Num, [&](int32 I) { BiomeBlend[B][I] = Everywhere[I] == B ? 1.f : 0.f; });
		if (NumBiomes > 1)
		{
			Blur(BiomeBlend[B], Passes);
		}
	}
}

void FTerragenWork::MakeSurfaces(FTerragenPlanetData& Out) const
{
	constexpr int32 Side = FTerragenGrid::TileVerts, Count = FTerragenTileSurfaces::NumWeights;
	Out.Surfaces.SetNum(Grid.NumTiles());
	ParallelFor(Grid.NumTiles(), [&](int32 Tile)
	{
		int32 Face, Level, TX, TY;
		FTerragenGrid::SplitTile(Tile, Face, Level, TX, TY);
		const int32 Step = 1 << (Grid.LeafLevel - Level);
		TArray<TPair<uint8, TArray<float>>> Layers;
		const auto Add = [&](uint8 Slice, int32 V, float Weight)
		{
			if (Weight > 0.004f)
			{
				TPair<uint8, TArray<float>>* Layer = Layers.FindByPredicate([Slice](const auto& L) { return L.Key == Slice; });
				if (!Layer)
				{
					Layer = &Layers.AddDefaulted_GetRef();
					Layer->Key = Slice;
					Layer->Value.SetNumZeroed(Count);
				}
				Layer->Value[V] += Weight;
			}
		};
		for (int32 V = 0; V < Count; ++V)
		{
			const int32 X = (TX * FTerragenGrid::TileCells + V % Side) * Step, Y = (TY * FTerragenGrid::TileCells + V / Side) * Step;
			const int32 Vert = Grid.VertIndex(Face, X, Y);
			const FVector3f Dir(Grid.VertDir(Face, X, Y));
			const float Incline = float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Out.VertNormal(Face, X, Y) | FVector(Dir), -1.0, 1.0))));
			const float FromWater = VertAverage(ShoreDistance, Face, X, Y);
			const float Ragged = Noise(Dir, 5, 1500) + 0.5f * Noise(Dir, 2, 1501);

			const float Cliff = SmoothStep01(33, 43, Incline + Ragged * 6);
			// Beaches are wide, riverbanks narrow
			const float BeachWidth = VertHeight[Vert] < 1.4f && bHasSea ? 3.2f + 2 * Ragged : 0.9f + 0.8f * Ragged;
			const float Shore = (1 - Cliff) * SmoothStep01(BeachWidth + 1.4f, BeachWidth, FromWater);

			float Blend[256], Sum = 0;
			for (int32 B = 0; B < In.Biomes.Num(); ++B)
			{
				const float W = VertAverage(BiomeBlend[B], Face, X, Y);
				Blend[B] = W > 0.01f ? FMath::Pow(W * FMath::Max(1 + 0.7f * Noise(Dir, 6, 1520 + B * 3) + 0.4f * Noise(Dir, 2.2f, 1521 + B * 3), 0.05f), 2.2f) : 0;
				Sum += Blend[B];
			}
			for (int32 B = 0; B < In.Biomes.Num(); ++B)
			{
				const float W = Sum > 0 ? Blend[B] / Sum : B == 0;
				Add(In.Biomes[B].Slices[0], V, W * (1 - Cliff) * (1 - Shore / FMath::Max(1 - Cliff, 0.001f)));
				Add(In.Biomes[B].Slices[1], V, W * Cliff);
				Add(In.Biomes[B].Slices[2], V, W * Shore);
			}
		}

		// Keep the eight that matter most
		TArray<TPair<float, int32>> Totals;
		for (int32 L = 0; L < Layers.Num(); ++L)
		{
			float Total = 0;
			for (const float W : Layers[L].Value)
			{
				Total += W;
			}
			Totals.Add({-Total, L});
		}
		Totals.Sort([&Layers](const auto& A, const auto& B) { return A.Key != B.Key ? A.Key < B.Key : Layers[A.Value].Key < Layers[B.Value].Key; });
		Totals.SetNum(FMath::Min(Totals.Num(), FTerragenTileSurfaces::MaxSurfaces));

		FTerragenTileSurfaces& S = Out.Surfaces[Tile];
		S.Count = uint8(Totals.Num());
		TArray<uint8> Planes;
		Planes.SetNumZeroed(S.Count * Count);
		for (int32 V = 0; V < Count; ++V)
		{
			float Sum = 0;
			for (const TPair<float, int32>& T : Totals)
			{
				Sum += Layers[T.Value].Value[V];
			}
			for (int32 K = 0; K < Totals.Num(); ++K)
			{
				Planes[K * Count + V] = Sum > 0 ? uint8(FMath::RoundToInt32(Layers[Totals[K].Value].Value[V] / Sum * 255)) : K == 0 ? 255 : 0;
			}
		}
		for (int32 K = 0; K < Totals.Num(); ++K)
		{
			S.Ids[K] = Layers[Totals[K].Value].Key;
		}
		S.Pack(Planes);
	});
}

float FTerragenWork::MakeWalkMap()
{
	const int32 Num = Dirs.Num();
	WalkFlags.SetNumUninitialized(Num);
	WalkCost.SetNumUninitialized(Num);
	Region.SetNumZeroed(Num);
	Each(Num, [&](int32 I)
	{
		ETerragenWalkFlags Flags = ETerragenWalkFlags::None;
		if (Slope[I] > Set.MaxWalkableSlope)
		{
			Flags |= ETerragenWalkFlags::TooSteep;
		}
		if (Depth[I] > Set.MaxWadingDepth)
		{
			Flags |= ETerragenWalkFlags::DeepWater;
		}
		else if (Depth[I] > 0)
		{
			Flags |= ETerragenWalkFlags::ShallowWater;
		}
		else if (ShoreDistance[I] < 1.5f)
		{
			Flags |= ETerragenWalkFlags::Shore;
		}
		WalkFlags[I] = uint8(Flags);
		const float Effort = Biome[I] == FTerragenPlanetData::NoBiome ? 1.f : In.Biomes[Biome[I]].WalkingEffort;
		const float Climb = FMath::Tan(FMath::DegreesToRadians(FMath::Min(Slope[I], 60.f)));
		const float Wade = Depth[I] > 0 ? 1 + 2 * Depth[I] / FMath::Max(Set.MaxWadingDepth, 0.1f) : 1;
		WalkCost[I] = uint8(FMath::Clamp(FMath::RoundToInt32(10 * Effort * (1 + 2.2f * Climb) * Wade), 1, 255));
	});

	const auto CanWalk = [this](int32 I) { return (WalkFlags[I] & FTerragenWalkCell::BlockMask) == 0; };
	TArray<int32> Groups, Sizes;
	Group([&](int32 A, int32 B) { return CanWalk(A) && CanWalk(B); }, Groups, Sizes);
	TArray<int32> Ranked;
	TBitArray<> Used(false, Sizes.Num());
	int32 DryCells = 0;
	for (int32 I = 0; I < Num; ++I)
	{
		DryCells += Depth[I] <= 0;
		if (CanWalk(I) && Sizes[Groups[I]] >= 12 && !Used[Groups[I]])
		{
			Used[Groups[I]] = true;
			Ranked.Add(Groups[I]);
		}
	}
	Ranked.StableSort([&Sizes](int32 A, int32 B) { return Sizes[A] > Sizes[B]; });
	TArray<int32> Number;
	Number.SetNumZeroed(Sizes.Num());
	for (int32 K = 0; K < FMath::Min(Ranked.Num(), int32(MAX_uint16)); ++K)
	{
		Number[Ranked[K]] = K + 1;
	}
	int32 Connected = 0;
	for (int32 I = 0; I < Num; ++I)
	{
		if (CanWalk(I))
		{
			Region[I] = Number[Groups[I]];
			WalkFlags[I] |= Region[I] == 0 ? uint8(ETerragenWalkFlags::Isolated) : 0;
			Connected += Region[I] == 1 && Depth[I] <= 0;
		}
	}
	return DryCells > 0 ? float(Connected) / DryCells : 0;
}

void FTerragenWork::PlacePlants(FTerragenPlanetData& Out, TArray<FString>& Facts)
{
	struct FPlaced
	{
		int32 Leaf;
		FTerragenItem Item;
	};
	struct FNeighbour
	{
		FVector3f Point;
		float Radius;
	};
	using FHashMap = TMap<FIntVector, TArray<FNeighbour, TInlineAllocator<4>>>;
	const auto KeyOf = [](const FVector3f& P, float Size) { return FIntVector(FMath::FloorToInt32(P.X / Size), FMath::FloorToInt32(P.Y / Size), FMath::FloorToInt32(P.Z / Size)); };
	const auto IsClear = [&](const FHashMap& Map, float Size, const FVector3f& P, TFunctionRef<float(float)> Needed)
	{
		const FIntVector Key = KeyOf(P, Size);
		for (int32 K = 0; K < 27; ++K)
		{
			if (const auto* Near = Map.Find(Key + FIntVector(K % 3 - 1, K / 3 % 3 - 1, K / 9 - 1)))
			{
				for (const FNeighbour& N : *Near)
				{
					if (FVector3f::DistSquared(N.Point, P) < FMath::Square(Needed(N.Radius)))
					{
						return false;
					}
				}
			}
		}
		return true;
	};

	TArray<FPlaced> Placed;
	FHashMap Solids;
	float WidestSolid = 0.5f;
	for (const FTerragenGeneratorPlant& P : In.Plants)
	{
		WidestSolid = FMath::Max(WidestSolid, P.Type.BlockRadius * P.Type.MaxScale / 100);
	}
	const float SolidSize = WidestSolid * 2 + 0.5f;
	TArray<int32> Counts;
	Counts.SetNumZeroed(In.Plants.Num());
	TArray<int32> Footprint, Window;

	for (const ETerragenLayer Layer : {ETerragenLayer::Tall, ETerragenLayer::Rock, ETerragenLayer::WaistHigh})
	{
		TArray<TArray<int32>> OfBiome;
		OfBiome.SetNum(In.Biomes.Num());
		float Widest = 1;
		for (int32 P = 0; P < In.Plants.Num(); ++P)
		{
			const FTerragenGeneratorPlant& Plant = In.Plants[P];
			if (Plant.Type.Layer == Layer && Plant.Density > 0 && OfBiome.IsValidIndex(Plant.Type.Biome))
			{
				OfBiome[Plant.Type.Biome].Add(P);
				Widest = FMath::Max(Widest, Plant.Spacing);
			}
		}

		// Every cell rolls for each plant. Twice as many as needed, because crowded ones are turned away.
		struct FCandidate
		{
			uint32 Order;
			int32 Cell;
			int32 Plant;
		};
		constexpr float Extra = 2;
		TArray<TArray<FCandidate>> Rows;
		TArray<TArray<double>> RowExpected;
		Rows.SetNum(6 * Grid.FaceCells);
		RowExpected.SetNum(Rows.Num());
		ParallelFor(Rows.Num(), [&](int32 Row)
		{
			RowExpected[Row].SetNumZeroed(In.Plants.Num());
			for (int32 X = 0; X < Grid.FaceCells; ++X)
			{
				const int32 Cell = Row * Grid.FaceCells + X;
				if (Sea[Cell] || Depth[Cell] > 0)
				{
					continue;
				}
				const uint32 H = TerragenHash::Of(Cell, Seed, 2000 + uint32(Layer));
				// Near a border, pick between biomes at random so they mingle
				float Roll = TerragenHash::Unit(H);
				int32 B = 0;
				while (B + 1 < In.Biomes.Num() && Roll >= BiomeBlend[B][Cell])
				{
					Roll -= BiomeBlend[B++][Cell];
				}
				const float Area = float(Grid.CellArea(X, Row % Grid.FaceCells));
				for (const int32 P : OfBiome[B])
				{
					const FTerragenGeneratorPlant& Plant = In.Plants[P];
					if (!Plant.Slope.Contains(Slope[Cell]) || !Plant.Altitude.Contains(Height[Cell]) || !Plant.ShoreDistance.Contains(ShoreDistance[Cell]))
					{
						continue;
					}
					const float Clump = 1 - Plant.Clumping + 2 * Plant.Clumping * SmoothStep01(-0.25f, 0.35f, Noise(Dirs[Cell], 28, 2100 + uint32(Layer) * 11 + B * 3));
					const float Expected = Plant.Density * Clump * Area;
					RowExpected[Row][P] += Expected;
					const uint32 HP = TerragenHash::Of(H, P);
					if (TerragenHash::Unit(HP) < Expected * Extra)
					{
						Rows[Row].Add({TerragenHash::Mix(HP + 1), Cell, P});
					}
				}
			}
		});
		TArray<FCandidate> All;
		TArray<double> Wanted;
		Wanted.SetNumZeroed(In.Plants.Num());
		for (int32 Row = 0; Row < Rows.Num(); ++Row)
		{
			All.Append(Rows[Row]);
			for (int32 P = 0; P < In.Plants.Num(); ++P)
			{
				Wanted[P] += RowExpected[Row][P];
			}
		}
		Algo::Sort(All, [](const FCandidate& A, const FCandidate& B)
		{
			return A.Order != B.Order ? A.Order < B.Order : A.Cell != B.Cell ? A.Cell < B.Cell : A.Plant < B.Plant;
		});

		FHashMap Taken;
		for (const FCandidate& C : All)
		{
			const FTerragenGeneratorPlant& Plant = In.Plants[C.Plant];
			if (Counts[C.Plant] >= Wanted[C.Plant])
			{
				continue;
			}
			int32 F, X, Y;
			Grid.SplitCell(C.Cell, F, X, Y);
			FPlaced New;
			New.Leaf = Grid.LeafOfCell(F, X, Y);
			New.Item.U = uint16(FMath::Min(((X & 63) + TerragenHash::Unit(TerragenHash::Mix(C.Order + 2))) * 1024.f, 65535.f));
			New.Item.V = uint16(FMath::Min(((Y & 63) + TerragenHash::Unit(TerragenHash::Mix(C.Order + 3))) * 1024.f, 65535.f));
			New.Item.Yaw = uint8(TerragenHash::Mix(C.Order + 4));
			New.Item.Scale = uint8(TerragenHash::Mix(C.Order + 5));
			New.Item.Type = uint16(C.Plant);
			const FVector Dir = Out.ItemDir(New.Item, New.Leaf);
			const FVector3f Point = FVector3f(Dir) * RadiusM;
			if (!IsClear(Taken, Widest, Point, [&](float Other) { return FMath::Max(Plant.Spacing, Other); }))
			{
				continue;
			}
			const float Solid = Plant.Type.BlockRadius * Plant.Type.ScaleOf(New.Item.Scale) / 100;
			if (!IsClear(Solids, SolidSize, Point, [&](float Other) { return Solid + Other + 0.4f; }))
			{
				continue;
			}
			if (Solid > 0)
			{
				// Only block ground if people can still walk all the way round
				Grid.CellsInDisc(Dir, Solid * 100, Footprint);
				Grid.CellsInDisc(Dir, (Solid + 3) * 100, Window);
				const TSet<int32> Under(Footprint);
				TSet<int32> Open;
				for (const int32 Cell : Window)
				{
					if (!Under.Contains(Cell) && (WalkFlags[Cell] & FTerragenWalkCell::BlockMask) == 0)
					{
						Open.Add(Cell);
					}
				}
				TArray<int32> Around;
				for (const int32 Cell : Footprint)
				{
					int32 Near[8];
					const int32 Count = Grid.GetNeighbours(Cell, Near);
					for (int32 K = 0; K < Count; ++K)
					{
						if (Open.Contains(Near[K]))
						{
							Around.AddUnique(Near[K]);
						}
					}
				}
				bool bWayRound = true;
				if (Around.Num() > 0)
				{
					TArray<int32> Stack = {Around[0]};
					Open.Remove(Around[0]);
					while (Stack.Num() > 0)
					{
						int32 Near[8];
						Grid.GetNeighbours(Stack.Pop(EAllowShrinking::No), Near);
						for (int32 K = 0; K < 4; ++K)
						{
							if (Open.Remove(Near[K]) > 0)
							{
								Stack.Add(Near[K]);
							}
						}
					}
					for (const int32 Cell : Around)
					{
						bWayRound &= !Open.Contains(Cell);
					}
				}
				else
				{
					for (const int32 Cell : Footprint)
					{
						bWayRound &= Region[Cell] == 0;
					}
				}
				if (!bWayRound)
				{
					continue;
				}
				for (const int32 Cell : Footprint)
				{
					WalkFlags[Cell] |= uint8(ETerragenWalkFlags::BlockedByVegetation);
				}
				Solids.FindOrAdd(KeyOf(Point, SolidSize)).Add({Point, Solid});
			}
			Taken.FindOrAdd(KeyOf(Point, Widest)).Add({Point, Plant.Spacing});
			Placed.Add(New);
			++Counts[C.Plant];
		}
	}

	Placed.StableSort([](const FPlaced& A, const FPlaced& B) { return A.Leaf < B.Leaf; });
	Out.TileItems.SetNumZeroed(Grid.NumLeafTiles() + 1);
	for (const FPlaced& P : Placed)
	{
		Out.Items.Add(P.Item);
		++Out.TileItems[P.Leaf + 1];
	}
	for (int32 L = 0; L < Grid.NumLeafTiles(); ++L)
	{
		Out.TileItems[L + 1] += Out.TileItems[L];
	}
	int32 PerLayer[4] = {};
	for (int32 P = 0; P < In.Plants.Num(); ++P)
	{
		PerLayer[int32(In.Plants[P].Type.Layer)] += Counts[P];
	}
	Facts.Add(FString::Printf(TEXT("Vegetation: %d trees, %d bushes, %d rocks"), PerLayer[int32(ETerragenLayer::Tall)], PerLayer[int32(ETerragenLayer::WaistHigh)], PerLayer[int32(ETerragenLayer::Rock)]));
}

// Large shape, sea level, drainage and erosion

#include "TerragenWork.h"

#include "Algo/Sort.h"

FTerragenWork::FTerragenWork(const FTerragenGeneratorInput& Input)
	: In(Input), Set(Input.Settings), Grid(double(Input.Settings.Radius) * 100), Seed(uint32(Input.Settings.Seed)), RadiusM(Input.Settings.Radius)
{
	Dirs = CellDirs(Grid);
}

TArray<FVector3f> FTerragenWork::CellDirs(const FTerragenGrid& G)
{
	TArray<FVector3f> Out;
	Out.SetNumUninitialized(G.NumCells());
	ParallelFor(6 * G.FaceCells, [&](int32 Row)
	{
		for (int32 X = 0; X < G.FaceCells; ++X)
		{
			Out[Row * G.FaceCells + X] = FVector3f(G.CellDir(Row / G.FaceCells, X, Row % G.FaceCells));
		}
	});
	return Out;
}

void FTerragenWork::Drain(const FTerragenGrid& G, const TArray<FVector3f>& D, const TArray<float>& H, const TArray<uint8>& Base, uint32 Seed, FDrainage& Out)
{
	// Priority flood: water rises from the sea inland, always continuing from the lowest edge reached so far
	const int32 Num = G.NumCells();
	Out.Filled = H;
	Out.Receiver.Init(INDEX_NONE, Num);
	Out.Order.Reset(Num);

	struct FEdge
	{
		float Level;
		// First come, first served on level ground, so flats drain by the shortest way
		int32 Turn;
		int32 Cell;
		bool operator<(const FEdge& Other) const { return Level != Other.Level ? Level < Other.Level : Turn < Other.Turn; }
	};
	TArray<FEdge> Heap;
	int32 Turn = 0;
	TBitArray<> Reached(false, Num);
	for (int32 I = 0; I < Num; ++I)
	{
		if (Base[I])
		{
			Reached[I] = true;
			Heap.Add({H[I], Turn++, I});
		}
	}
	if (Heap.IsEmpty())
	{
		int32 Lowest = 0;
		for (int32 I = 1; I < Num; ++I)
		{
			Lowest = H[I] < H[Lowest] ? I : Lowest;
		}
		Reached[Lowest] = true;
		Heap.Add({H[Lowest], Turn++, Lowest});
	}
	Heap.Heapify();
	while (Heap.Num() > 0)
	{
		FEdge Edge;
		Heap.HeapPop(Edge, EAllowShrinking::No);
		Out.Order.Add(Edge.Cell);
		int32 Near[8];
		const int32 Count = G.GetNeighbours(Edge.Cell, Near);
		for (int32 K = 0; K < Count; ++K)
		{
			const int32 Next = Near[K];
			if (!Reached[Next])
			{
				Reached[Next] = true;
				Out.Receiver[Next] = Edge.Cell;
				Out.Filled[Next] = FMath::Max(H[Next], Edge.Level);
				Heap.HeapPush({Out.Filled[Next], Turn++, Next});
			}
		}
	}

	// Outside hollows, follow the steepest way down instead, with a little randomness to avoid grid-shaped rivers
	ParallelFor((Num + 4095) / 4096, [&](int32 B)
	{
		for (int32 I = B * 4096; I < FMath::Min(Num, (B + 1) * 4096); ++I)
		{
			if (Out.Receiver[I] == INDEX_NONE || H[I] < Out.Filled[I])
			{
				continue;
			}
			int32 Near[8];
			const int32 Count = G.GetNeighbours(I, Near);
			float Best = 0;
			for (int32 K = 0; K < Count; ++K)
			{
				const float Drop = Out.Filled[I] - Out.Filled[Near[K]];
				if (Drop > 0)
				{
					const float Steep = Drop / FVector3f::Dist(D[I], D[Near[K]]) * (0.8f + 0.4f * TerragenHash::Unit(TerragenHash::Of(I, Near[K], Seed)));
					if (Steep > Best)
					{
						Best = Steep;
						Out.Receiver[I] = Near[K];
					}
				}
			}
		}
	});
}

/** Lowers ground until no neighbouring cells differ by more than their slope limit, in any direction. */
static void LimitSlopes(const FTerragenGrid& G, const TArray<FVector3f>& D, const TArray<uint8>& Base, const TArray<float>& Steepest, TArray<float>& H)
{
	struct FEntry
	{
		float Level;
		int32 Cell;
		bool operator<(const FEntry& Other) const { return Level != Other.Level ? Level < Other.Level : Cell < Other.Cell; }
	};
	const float RadiusM = float(G.Radius / 100);
	TArray<FEntry> Heap;
	Heap.Reserve(H.Num());
	for (int32 I = 0; I < H.Num(); ++I)
	{
		Heap.Add({Base[I] ? 0.f : H[I], I});
	}
	Heap.Heapify();
	while (Heap.Num() > 0)
	{
		FEntry Entry;
		Heap.HeapPop(Entry, EAllowShrinking::No);
		if (!Base[Entry.Cell] && Entry.Level > H[Entry.Cell])
		{
			continue;
		}
		int32 Near[8];
		const int32 Count = G.GetNeighbours(Entry.Cell, Near);
		for (int32 K = 0; K < Count; ++K)
		{
			const int32 Next = Near[K];
			if (!Base[Next] && H[Next] > Entry.Level)
			{
				const float Most = Entry.Level + (Steepest[Next] + Steepest[Entry.Cell]) / 2 * FVector3f::Dist(D[Entry.Cell], D[Next]) * RadiusM;
				if (H[Next] > Most)
				{
					H[Next] = Most;
					Heap.HeapPush({Most, Next});
				}
			}
		}
	}
}

void FTerragenWork::MakeLand(FTerragenProgress Progress, bool& bGo)
{
	const float Rugged = Set.Ruggedness;
	// A quarter of the relief is sea floor, if there is any
	const float LandRelief = Set.Relief * (Set.WaterCoverage > 0 ? 0.75f : 1);
	const auto Continents = [this](const FVector3f& Dir)
	{
		const FVector3f Bent = (Dir + FVector3f(Noise(Dir, RadiusM * 0.5f, 900), Noise(Dir, RadiusM * 0.5f, 901), Noise(Dir, RadiusM * 0.5f, 902)) * 0.18f).GetUnsafeNormal();
		// Smaller bends give coasts their coves and headlands
		const FVector3f Crinkled = (Bent + FVector3f(Noise(Dir, 38, 903), Noise(Dir, 38, 904), Noise(Dir, 38, 905)) * (11 / RadiusM)
			+ FVector3f(Noise(Dir, 13, 906), Noise(Dir, 13, 907), Noise(Dir, 13, 908)) * (3.5f / RadiusM)).GetUnsafeNormal();
		return Fractal(Crinkled, RadiusM * 0.75f, 6, 1);
	};

	// Sea level: the height that puts the requested share of the surface under water
	const int32 Num = Grid.NumCells();
	TArray<float> C;
	C.SetNumUninitialized(Num);
	Each(Num, [&](int32 I) { C[I] = Continents(Dirs[I]); });
	TArray<int32> Sorted;
	Sorted.SetNumUninitialized(Num);
	for (int32 I = 0; I < Num; ++I)
	{
		Sorted[I] = I;
	}
	Algo::Sort(Sorted, [&C](int32 A, int32 B) { return C[A] != C[B] ? C[A] < C[B] : A < B; });
	const auto AreaOf = [this](int32 Cell)
	{
		int32 F, X, Y;
		Grid.SplitCell(Cell, F, X, Y);
		return Grid.CellArea(X, Y);
	};
	double Total = 0;
	for (int32 I = 0; I < Num; ++I)
	{
		Total += AreaOf(I);
	}
	// Rivers need somewhere to go, so a planet with rivers or lakes but no sea gets one low lake
	const bool bDry = Set.WaterCoverage <= 0 && Set.Rivers <= 0 && Set.Lakes <= 0;
	const double Coverage = bDry ? 0 : FMath::Max(double(Set.WaterCoverage), 0.015);
	double Under = 0;
	int32 Cut = 0;
	while (Cut < Num && Under < Coverage * Total)
	{
		Under += AreaOf(Sorted[Cut++]);
	}
	bHasSea = !bDry;
	const float SeaCut = Cut > 0 ? C[Sorted[FMath::Min(Cut, Num - 1)]] : C[Sorted[0]] - 1;
	const float HighCut = C[Sorted[int32(Num * 0.985)]], LowCut = C[Sorted[0]];
	Sorted.Empty();
	Sea.SetNumZeroed(Num);
	Each(Num, [&](int32 I) { Sea[I] = C[I] < SeaCut; });

	// Fill in puddles and remove specks of land that are too small to matter
	{
		TArray<int32> Group1, Sizes;
		Group([this](int32 A, int32 B) { return Sea[A] == Sea[B]; }, Group1, Sizes);
		const float CellM2 = float(Total / Num);
		int32 Largest[2] = {INDEX_NONE, INDEX_NONE};
		for (int32 I = 0; I < Num; ++I)
		{
			int32& L = Largest[Sea[I]];
			L = L == INDEX_NONE || Sizes[Group1[I]] > Sizes[L] ? Group1[I] : L;
		}
		for (int32 I = 0; I < Num; ++I)
		{
			if (Group1[I] != Largest[Sea[I]] && Sizes[Group1[I]] * CellM2 < (Sea[I] ? 600 : 120) * FMath::Min(RadiusM / 250, 1.f))
			{
				Sea[I] = !Sea[I];
			}
		}
	}

	const auto RawHeight = [&](const FVector3f& Dir, float Continent)
	{
		const float Inland = FMath::Clamp((Continent - SeaCut) / FMath::Max(HighCut - SeaCut, 0.01f), 0.f, 1.f);
		const float Coast = SmoothStep01(-0.02f, 0.3f, Inland);
		const float Hills = 0.5f + 0.5f * Fractal(Dir, 95, 5, 100);
		const float Mountains = SmoothStep01(-0.15f, 0.4f, Fractal(Dir, 380, 2, 200) + (Rugged - 0.5f) * 0.7f);
		const FVector3f Bent = (Dir + FVector3f(Noise(Dir, 90, 310), Noise(Dir, 90, 311), Noise(Dir, 90, 312)) * (14.f / RadiusM)).GetUnsafeNormal();
		const float Ridge = FMath::Pow(Ridges(Bent, 210, 6, 300), 1.25f);
		return LandRelief * Coast * (0.05f + 0.22f * Inland + 0.25f * Hills * (0.5f + Rugged) + Mountains * (0.3f + 0.9f * Rugged) * Ridge);
	};

	// Most ground is soft enough to walk up. Hard rock stands in places as cliffs.
	const auto SteepestAt = [&](const FVector3f& Dir)
	{
		const float Hard = SmoothStep01(0.12f, 0.45f, Fractal(Dir, 75, 2, 400));
		return FMath::Tan(FMath::DegreesToRadians(FMath::Lerp(18 + 18 * Rugged, 28 + 48 * Rugged, Hard)));
	};

	// Erosion works from a coarse grid to the full one: big valleys first, then finer ones inside them
	const int32 First = FMath::Max(Grid.LeafLevel - 2, 0);
	TArray<float> H, Raw;
	FDrainage Water;
	for (int32 Level = First; Level <= Grid.LeafLevel; ++Level)
	{
		const FTerragenGrid G(Grid.Radius, Level);
		const int32 Count = G.NumCells();
		const int32 Ratio = 1 << (Grid.LeafLevel - Level);
		const TArray<FVector3f> D = Level == Grid.LeafLevel ? Dirs : CellDirs(G);
		TArray<uint8> Base;
		Base.SetNumUninitialized(Count);
		TArray<float> NewRaw;
		NewRaw.SetNumUninitialized(Count);
		Each(Count, [&](int32 I)
		{
			int32 F, X, Y;
			G.SplitCell(I, F, X, Y);
			int32 Wet = 0;
			for (int32 K = 0; K < Ratio * Ratio; ++K)
			{
				Wet += Sea[Grid.CellIndex(F, X * Ratio + K % Ratio, Y * Ratio + K / Ratio)];
			}
			Base[I] = Wet * 2 > Ratio * Ratio;
			NewRaw[I] = Base[I] ? 0 : FMath::Max(RawHeight(D[I], Level == Grid.LeafLevel ? C[I] : Continents(D[I])), 0.02f);
		});
		if (Level == First)
		{
			H = NewRaw;
		}
		else
		{
			// Carry the eroded land over from the coarser grid and add only the detail it could not hold
			const FTerragenGrid Prev(Grid.Radius, Level - 1);
			TArray<float> Next;
			Next.SetNumUninitialized(Count);
			Each(Count, [&](int32 I)
			{
				int32 F, X, Y;
				G.SplitCell(I, F, X, Y);
				const float PX = (X + 0.5f) / 2 - 0.5f, PY = (Y + 0.5f) / 2 - 0.5f;
				const int32 X0 = FMath::FloorToInt32(PX), Y0 = FMath::FloorToInt32(PY);
				float Old = 0, OldRaw = 0, Weight = 0;
				for (int32 K = 0; K < 4; ++K)
				{
					const int32 CX = X0 + (K & 1), CY = Y0 + (K >> 1);
					const int32 Cell = Prev.CellIndexWrapped(F, CX, CY);
					if (Cell != INDEX_NONE)
					{
						const float W = (1 - FMath::Abs(PX - CX)) * (1 - FMath::Abs(PY - CY));
						Old += H[Cell] * W;
						OldRaw += Raw[Cell] * W;
						Weight += W;
					}
				}
				Next[I] = Base[I] ? 0 : FMath::Max((Old + (NewRaw[I] * Weight - OldRaw) * (1 - 0.6f * Set.Erosion)) / Weight, 0.02f);
			});
			H = MoveTemp(Next);
		}
		Raw = MoveTemp(NewRaw);

		const int32 Steps = Level == First ? 24 : Level == Grid.LeafLevel ? 3 : 8;
		const float Reach = Level == First ? 5.f : 1.f;
		const float Strength = Reach * FMath::Square(Set.Erosion) * 2 / Steps;
		TArray<float> Drains, Steepest;
		Steepest.SetNumUninitialized(Count);
		Each(Count, [&](int32 I) { Steepest[I] = SteepestAt(D[I]); });
		for (int32 Step = 0; Step < Steps && Set.Erosion > 0; ++Step)
		{
			bGo = bGo && Progress(0.04f + 0.3f * (Level - First + float(Step) / Steps) / (Grid.LeafLevel - First + 1), TEXT("Wearing down the land"));
			if (!bGo)
			{
				return;
			}
			Drain(G, D, H, Base, Seed + Step, Water);
			Drains.SetNumUninitialized(Count);
			Each(Count, [&](int32 I)
			{
				int32 F, X, Y;
				G.SplitCell(I, F, X, Y);
				Drains[I] = float(G.CellArea(X, Y));
			});
			for (int32 K = Count - 1; K >= 0; --K)
			{
				const int32 Cell = Water.Order[K];
				if (Water.Receiver[Cell] != INDEX_NONE)
				{
					Drains[Water.Receiver[Cell]] += Drains[Cell];
				}
			}
			for (const int32 Cell : Water.Order)
			{
				const int32 To = Water.Receiver[Cell];
				if (To != INDEX_NONE && !Base[Cell])
				{
					const float Gap = FVector3f::Dist(D[Cell], D[To]) * RadiusM;
					// It takes some water to cut a channel. Without this every slope turns into razor ridges.
					const float F = Strength * FMath::Max(FMath::Sqrt(Drains[Cell]) - 9, 0.f) / Gap;
					H[Cell] = (H[Cell] + F * H[To]) / (1 + F);
					H[Cell] = FMath::Min(H[Cell], H[To] + Steepest[Cell] * Gap);
				}
			}
		}
		LimitSlopes(G, D, Base, Steepest, H);
	}

	// Fit the result to the requested relief
	float Highest = 0.01f;
	for (int32 I = 0; I < Num; ++I)
	{
		Highest = FMath::Max(Highest, H[I]);
	}
	const float Scale = LandRelief / Highest;
	Height.SetNumUninitialized(Num);

	TArray<int32> Coastline, NearCoast;
	TArray<float> FromCoast;
	for (int32 I = 0; I < Num; ++I)
	{
		int32 Near[8];
		const int32 Count = Grid.GetNeighbours(I, Near);
		for (int32 K = 0; K < Count; ++K)
		{
			if (Sea[Near[K]] && !Sea[I])
			{
				Coastline.Add(I);
				break;
			}
		}
	}
	Nearest(Coastline, 40, NearCoast, FromCoast);
	Each(Num, [&](int32 I)
	{
		if (Sea[I])
		{
			// Shelving gently from the beach, then down to the deep
			const float Deep = Set.Relief * 0.25f * FMath::Sqrt(FMath::Clamp((SeaCut - C[I]) / FMath::Max(SeaCut - LowCut, 0.01f), 0.f, 1.f));
			const float Shelf = FromCoast[I] * (0.14f + 0.1f * Noise(Dirs[I], 40, 500));
			Height[I] = -FMath::Max(0.12f, FMath::Min(Deep + 0.4f, 0.1f + Shelf));
		}
		else
		{
			const float Beach = FromCoast[I] < 40 ? 0.12f + FromCoast[I] * (0.25f + 0.6f * FMath::Max(Noise(Dirs[I], 60, 501), 0.f) * (1 + Rugged)) : MAX_flt;
			Height[I] = FMath::Min(0.12f + H[I] * Scale, FMath::Max(Beach, 0.12f + H[I] * Scale * SmoothStep01(0, 25, FromCoast[I])));
		}
	});

	// Scaling changed the slopes, so limit them again, then flatten the valley floors
	TArray<float> Drains, Valley, Steepest;
	Drains.SetNumUninitialized(Num);
	Valley.SetNumUninitialized(Num);
	Steepest.SetNumUninitialized(Num);
	Each(Num, [&](int32 I) { Steepest[I] = SteepestAt(Dirs[I]); });
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		LimitSlopes(Grid, Dirs, Sea, Steepest, Height);
		Drain(Grid, Dirs, Height, Sea, Seed + 40 + Pass, Water);
		Each(Num, [&](int32 I)
		{
			int32 F, X, Y;
			Grid.SplitCell(I, F, X, Y);
			Drains[I] = float(Grid.CellArea(X, Y));
			Height[I] = Sea[I] ? Height[I] : FMath::Max(Height[I], Water.Filled[I]);
		});
		for (int32 K = Num - 1; K >= 0; --K)
		{
			if (Water.Receiver[Water.Order[K]] != INDEX_NONE)
			{
				Drains[Water.Receiver[Water.Order[K]]] += Drains[Water.Order[K]];
			}
		}
		for (const int32 Cell : Water.Order)
		{
			const int32 To = Water.Receiver[Cell];
			Valley[Cell] = To == INDEX_NONE || Sea[Cell] || Drains[Cell] > 1500 ? FMath::Max(Height[Cell], 0.f) : Valley[To];
		}
		if (Pass == 0)
		{
			// Smoothed, because two sides of a ridge can belong to valleys of very different depth
			const float Floor = 3.5f * Set.Erosion;
			TArray<float> Lower;
			Lower.SetNumUninitialized(Num);
			Each(Num, [&](int32 I)
			{
				const float Above = Sea[I] ? 0 : FMath::Max(Height[I] - Valley[I], 0.f);
				Lower[I] = Above > 0 ? Above * Floor / (Above + Floor) : 0;
			});
			Blur(Lower, 10);
			Each(Num, [&](int32 I) { Height[I] = Sea[I] ? Height[I] : Height[I] - Lower[I]; });
			const TArray<float> Sharp = Height;
			Blur(Height, 2);
			Each(Num, [&](int32 I) { Height[I] = Sea[I] ? Sharp[I] : FMath::Max(Height[I], 0.1f); });
		}
	}
	HighestLand = 0.01f;
	for (int32 I = 0; I < Num; ++I)
	{
		HighestLand = FMath::Max(HighestLand, Height[I]);
	}
}

// ---------------------------------------------------------------- Shared tools

void FTerragenWork::Spread(const TArray<TPair<int32, int32>>& Seeds, float Reach, TFunctionRef<float(int32 Cell, int32 Value)> Metric, TArray<int32>& OutValue, TArray<float>& OutDistance) const
{
	OutValue.Init(INDEX_NONE, Dirs.Num());
	OutDistance.Init(MAX_flt, Dirs.Num());
	TArray<int32> Queue;
	TBitArray<> Waiting(false, Dirs.Num());
	for (const TPair<int32, int32>& From : Seeds)
	{
		const float Distance = Metric(From.Key, From.Value);
		if (Distance < OutDistance[From.Key])
		{
			OutDistance[From.Key] = Distance;
			OutValue[From.Key] = From.Value;
			if (!Waiting[From.Key])
			{
				Waiting[From.Key] = true;
				Queue.Add(From.Key);
			}
		}
	}
	for (int32 Next = 0; Next < Queue.Num(); ++Next)
	{
		const int32 Cell = Queue[Next];
		Waiting[Cell] = false;
		int32 Near[8];
		const int32 Count = Grid.GetNeighbours(Cell, Near);
		for (int32 K = 0; K < Count; ++K)
		{
			const float Distance = Metric(Near[K], OutValue[Cell]);
			if (Distance < OutDistance[Near[K]] - 1e-4f && Distance <= Reach)
			{
				OutDistance[Near[K]] = Distance;
				OutValue[Near[K]] = OutValue[Cell];
				if (!Waiting[Near[K]])
				{
					Waiting[Near[K]] = true;
					Queue.Add(Near[K]);
				}
			}
		}
		if (Next > 1 << 22 && Next * 2 > Queue.Num())
		{
			Queue.RemoveAt(0, Next + 1, EAllowShrinking::No);
			Next = -1;
		}
	}
}

void FTerragenWork::Nearest(const TArray<int32>& Seeds, float Reach, TArray<int32>& OutSeed, TArray<float>& OutDistance) const
{
	TArray<TPair<int32, int32>> Pairs;
	Pairs.Reserve(Seeds.Num());
	for (const int32 Cell : Seeds)
	{
		Pairs.Add({Cell, Cell});
	}
	Spread(Pairs, Reach, [this](int32 Cell, int32 From) { return CellGap(Cell, From); }, OutSeed, OutDistance);
}

void FTerragenWork::Blur(TArray<float>& Field, int32 Passes) const
{
	TArray<float> Next;
	Next.SetNumUninitialized(Field.Num());
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		Each(Field.Num(), [&](int32 I)
		{
			int32 Near[8];
			const int32 Count = Grid.GetNeighbours(I, Near);
			float Sum = Field[I];
			for (int32 K = 0; K < Count; ++K)
			{
				Sum += Field[Near[K]];
			}
			Next[I] = Sum / (Count + 1);
		});
		Swap(Field, Next);
	}
}

int32 FTerragenWork::Group(TFunctionRef<bool(int32 A, int32 B)> Same, TArray<int32>& OutGroup, TArray<int32>& OutSizes) const
{
	OutGroup.Init(INDEX_NONE, Dirs.Num());
	OutSizes.Reset();
	TArray<int32> Stack;
	for (int32 I = 0; I < Dirs.Num(); ++I)
	{
		if (OutGroup[I] != INDEX_NONE)
		{
			continue;
		}
		const int32 Id = OutSizes.Add(0);
		OutGroup[I] = Id;
		Stack.Add(I);
		while (Stack.Num() > 0)
		{
			const int32 Cell = Stack.Pop(EAllowShrinking::No);
			++OutSizes[Id];
			int32 Near[8];
			Grid.GetNeighbours(Cell, Near);
			// Sides only, so nothing squeezes through a corner
			for (int32 K = 0; K < 4; ++K)
			{
				if (OutGroup[Near[K]] == INDEX_NONE && Same(Cell, Near[K]))
				{
					OutGroup[Near[K]] = Id;
					Stack.Add(Near[K]);
				}
			}
		}
	}
	return OutSizes.Num();
}

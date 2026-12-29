// Lakes, rivers, riverbeds and the final height of every vertex

#include "TerragenWork.h"

#include "Algo/Reverse.h"

void FTerragenWork::MeasureShore(TFunctionRef<bool(int32 Cell)> IsWet)
{
	TArray<uint8> Wet;
	Wet.SetNumUninitialized(Dirs.Num());
	TArray<int32> WetEdge, DryEdge;
	for (int32 I = 0; I < Dirs.Num(); ++I)
	{
		Wet[I] = IsWet(I);
	}
	for (int32 I = 0; I < Dirs.Num(); ++I)
	{
		int32 Near[8];
		const int32 Count = Grid.GetNeighbours(I, Near);
		for (int32 K = 0; K < Count; ++K)
		{
			if (Wet[Near[K]] != Wet[I])
			{
				(Wet[I] ? WetEdge : DryEdge).Add(I);
				break;
			}
		}
	}
	TArray<int32> Unused;
	TArray<float> ToWet, ToDry;
	Nearest(WetEdge, 200, Unused, ToWet);
	Nearest(DryEdge, 200, Unused, ToDry);
	ShoreDistance.SetNumUninitialized(Dirs.Num());
	Each(Dirs.Num(), [&](int32 I) { ShoreDistance[I] = Wet[I] ? -FMath::Min(ToDry[I], 1000.f) : FMath::Min(ToWet[I], 1000.f); });
}

void FTerragenWork::MakeLakesAndRivers()
{
	const int32 Num = Dirs.Num();
	LakeOf.Init(INDEX_NONE, Num);
	FDrainage W;
	double LandArea = 0;
	const auto Measure = [&]
	{
		Drain(Grid, Dirs, Height, Sea, Seed + 50, W);
		Catchment.SetNumUninitialized(Num);
		Each(Num, [&](int32 I)
		{
			int32 F, X, Y;
			Grid.SplitCell(I, F, X, Y);
			Catchment[I] = float(Grid.CellArea(X, Y));
		});
		LandArea = 0;
		for (int32 I = 0; I < Num; ++I)
		{
			LandArea += Sea[I] ? 0 : Catchment[I];
		}
		for (int32 K = Num - 1; K >= 0; --K)
		{
			const int32 Cell = W.Order[K];
			if (W.Receiver[Cell] != INDEX_NONE && !Sea[Cell])
			{
				Catchment[W.Receiver[Cell]] += Catchment[Cell];
			}
		}
	};
	Measure();
	Each(Num, [&](int32 I) { Height[I] = Sea[I] ? Height[I] : FMath::Max(Height[I], W.Filled[I]); });

	// ---- Lakes: scoop basins out of gentle ground that already gathers water
	struct FBasin
	{
		int32 Center = INDEX_NONE;
		float Radius = 0;
		/** Lowest ground round the edge, where the lake spills over */
		float Rim = 0;
		float BankSlope = 0;
		/** A lake is a few overlapping rounds */
		FVector3f Middle[4];
		float Size[4];

		/** Banks may be this wide: big lakes need gentler surroundings */
		float BankWidth() const { return Radius * 0.35f + 8; }
		/** Nothing further than this from the centre is touched */
		float Reach() const { return Radius * 1.3f + BankWidth() + 5; }
		/** Highest the ground may be at a distance from the edge */
		float Bank(float Out) const { return FMath::Max(Rim, Rim + (Out - 1.5f) * BankSlope); }
	};
	// Distance to the wobbly edge. Below 0 is inside the lake.
	const auto Outline = [this](const FBasin& B, int32 Cell)
	{
		const float R = B.Radius;
		float Nearby = MAX_flt;
		for (int32 K = 0; K < 4; ++K)
		{
			const float Out = FVector3f::Dist(Dirs[Cell], B.Middle[K]) * RadiusM - B.Size[K];
			const float Mix = FMath::Clamp(0.5f + 0.5f * (Nearby - Out) / (R * 0.25f), 0.f, 1.f);
			Nearby = Nearby == MAX_flt ? Out : FMath::Lerp(Nearby, Out, Mix) - R * 0.25f * Mix * (1 - Mix);
		}
		return Nearby + R * (0.16f * Noise(Dirs[Cell], R * 0.8f, 640) + 0.07f * Noise(Dirs[Cell], R * 0.33f, 641));
	};

	WantedLakes = Set.Lakes > 0 ? FMath::Max(1, FMath::RoundToInt32(LandArea / (200000 * FMath::Pow(0.15f, Set.Lakes) * FMath::Pow(RadiusM / 250, 0.7f)))) : 0;
	const float LargestLake = FMath::Clamp(RadiusM * 0.1f, 6.f, 45.f), SmallestLake = LargestLake * 0.22f;
	constexpr float LowestRim = 0.4f;
	MeasureShore([this](int32 I) { return Sea[I] != 0; });
	const auto MayHold = [&](int32 Cell, float R)
	{
		return !Sea[Cell] && Height[Cell] > LowestRim && ShoreDistance[Cell] >= R * 1.4f + 10 && Catchment[Cell] >= R * R && Catchment[Cell] <= LandArea * 0.3;
	};
	TArray<int32> Places;
	for (int32 I = 0; I < Num && WantedLakes > 0; ++I)
	{
		if (MayHold(I, SmallestLake))
		{
			Places.Add(I);
		}
	}

	// One large lake, then smaller and smaller ones. Each search starts out picky: the longer it takes, the smaller the lake and the steeper its banks may be.
	TArray<FBasin> Basins;
	constexpr int32 Batches = 40, Batch = 48;
	for (int32 Turn = 0; Turn < WantedLakes * Batches && Places.Num() > 0; ++Turn)
	{
		const int32 Lake = Turn / Batches;
		const float Late = float(Turn % Batches) / Batches;
		const float Target = LargestLake * FMath::Max(FMath::Pow(0.82f, float(Lake)), 0.4f);
		FBasin Found[Batch];
		ParallelFor(Batch, [&](int32 K)
		{
			const uint32 Try = Turn * Batch + K;
			FBasin B;
			B.Radius = FMath::Lerp(Target, SmallestLake, Late * (0.6f + 0.4f * TerragenHash::Unit(TerragenHash::Of(Try, Seed, 62))));
			B.BankSlope = 0.3f + 0.2f * Late;
			const int32 Cell = Places[TerragenHash::Of(Try, Seed, 61) % uint32(Places.Num())];
			const float R = B.Radius;
			if (!MayHold(Cell, R))
			{
				return;
			}
			int32 Down = Cell;
			for (int32 S = 0; S < 14 && W.Receiver[Down] != INDEX_NONE; ++S)
			{
				Down = W.Receiver[Down];
			}
			if (Height[Cell] - Height[Down] > CellGap(Cell, Down) * (0.06f + 0.2f * Late))
			{
				return;
			}

			const FVector3f Side = (Dirs[Cell] ^ FVector3f(0.31f, 0.87f, -0.38f)).GetSafeNormal(), Up = Dirs[Cell] ^ Side;
			B.Middle[0] = Dirs[Cell];
			B.Size[0] = R * 0.62f;
			const auto Beside = [&](float Angle, float Away) { return (Dirs[Cell] + (Side * FMath::Cos(Angle) + Up * FMath::Sin(Angle)) * (Away / RadiusM)).GetUnsafeNormal(); };
			for (int32 M = 1; M < 4; ++M)
			{
				const uint32 H = TerragenHash::Of(Try, Seed, 63 + M);
				B.Middle[M] = Beside(TerragenHash::Unit(H) * UE_TWO_PI, R * (0.35f + 0.3f * TerragenHash::Unit(TerragenHash::Mix(H))));
				B.Size[M] = R * (0.3f + 0.25f * TerragenHash::Unit(TerragenHash::Mix(H + 1)));
			}
			// Most places fail, so look along a few lines before measuring every cell
			for (int32 Line = 0; Line < 16; ++Line)
			{
				for (float Away = R * 0.4f; Away < R * 1.3f; Away += 1.4f)
				{
					const int32 C = CellAt(Beside(Line * UE_TWO_PI / 16, Away));
					const float Out = Outline(B, C);
					if (Out >= 0 && Height[C] < LowestRim && Out < 1.5f)
					{
						return;
					}
				}
			}
			TArray<int32> Disc;
			Grid.CellsInDisc(FVector(Dirs[Cell]), B.Reach() * 100, Disc);
			TArray<float> Out;
			Out.SetNumUninitialized(Disc.Num());
			B.Rim = MAX_flt;
			for (int32 D = 0; D < Disc.Num(); ++D)
			{
				Out[D] = Outline(B, Disc[D]);
				if (Out[D] >= 0 && Out[D] < 1.5f)
				{
					B.Rim = FMath::Min(B.Rim, Height[Disc[D]]);
				}
			}
			if (B.Rim < LowestRim || B.Rim == MAX_flt)
			{
				return;
			}
			// The banks must meet the untouched ground before the edge of the reshaped area
			for (int32 D = 0; D < Disc.Num(); ++D)
			{
				if (Out[D] > B.BankWidth() && Height[Disc[D]] > B.Bank(Out[D]))
				{
					return;
				}
			}
			B.Center = Cell;
			Found[K] = B;
		});
		for (const FBasin& B : Found)
		{
			if (B.Center == INDEX_NONE || Basins.ContainsByPredicate([&](const FBasin& Other) { return CellGap(B.Center, Other.Center) < B.Reach() + Other.Reach(); }))
			{
				continue;
			}
			const float Level = B.Rim - 0.05f;
			const float Deepest = FMath::Clamp(B.Radius * 0.11f, 0.7f, 4.f);
			TArray<int32> Disc;
			Grid.CellsInDisc(FVector(Dirs[B.Center]), B.Reach() * 100, Disc);
			for (const int32 C : Disc)
			{
				const float Out = Outline(B, C);
				Height[C] = Out < 0 ? Level - FMath::Min(Deepest, 0.12f - Out * (0.16f + 0.08f * Noise(Dirs[C], 9, 650))) : FMath::Min(Height[C], B.Bank(Out));
			}
			Basins.Add(B);
			// On to the next lake
			Turn = (Lake + 1) * Batches - 1;
			break;
		}
	}
	if (Basins.Num() > 0)
	{
		Measure();
		TArray<int32> Groups, Sizes;
		const auto IsHollow = [&](int32 I) { return !Sea[I] && W.Filled[I] > Height[I] + 0.01f; };
		Group([&](int32 A, int32 B) { return IsHollow(A) == IsHollow(B); }, Groups, Sizes);
		TMap<int32, int32> LakeOfGroup;
		for (const FBasin& B : Basins)
		{
			if (IsHollow(B.Center) && !LakeOfGroup.Contains(Groups[B.Center]))
			{
				LakeOfGroup.Add(Groups[B.Center], Lakes.Num());
				Lakes.AddDefaulted_GetRef().Level = W.Filled[B.Center];
			}
		}
		for (int32 I = 0; I < Num; ++I)
		{
			const int32* Lake = IsHollow(I) ? LakeOfGroup.Find(Groups[I]) : nullptr;
			if (Lake)
			{
				int32 F, X, Y;
				Grid.SplitCell(I, F, X, Y);
				LakeOf[I] = *Lake;
				Lakes[*Lake].Cells.Add(I);
				Lakes[*Lake].Area += float(Grid.CellArea(X, Y));
			}
			else if (!Sea[I])
			{
				Height[I] = FMath::Max(Height[I], W.Filled[I]);
			}
		}
	}

	// ---- Rivers: follow the water wherever enough of it gathers
	const float Threshold = Set.Rivers > 0 ? 40000.f * FMath::Pow(0.06f, Set.Rivers) * FMath::Pow(RadiusM / 250, 0.7f) : MAX_flt;
	const auto IsRiver = [&](int32 I) { return !Sea[I] && LakeOf[I] == INDEX_NONE && Catchment[I] >= Threshold; };
	TArray<int32> MainDonor;
	MainDonor.Init(INDEX_NONE, Num);
	struct FStart
	{
		int32 Cell;
		int32 Joins;
	};
	TArray<FStart> Starts;
	for (int32 I = 0; I < Num; ++I)
	{
		const int32 To = W.Receiver[I];
		if (Sea[I] || To == INDEX_NONE || Catchment[I] < Threshold)
		{
			continue;
		}
		if (IsRiver(To) && (MainDonor[To] == INDEX_NONE || Catchment[I] > Catchment[MainDonor[To]]))
		{
			MainDonor[To] = I;
		}
		if (IsRiver(I) && (Sea[To] || LakeOf[To] != INDEX_NONE))
		{
			Starts.Add({I, INDEX_NONE});
		}
	}
	Starts.Sort([this](const FStart& A, const FStart& B) { return Catchment[A.Cell] != Catchment[B.Cell] ? Catchment[A.Cell] > Catchment[B.Cell] : A.Cell < B.Cell; });

	for (int32 S = 0; S < Starts.Num(); ++S)
	{
		const FStart Start = Starts[S];
		FRiver River;
		River.Joins = Start.Joins;
		River.Catchment = Catchment[Start.Cell];
		const int32 End = W.Receiver[Start.Cell];
		River.EndsInLake = LakeOf[End];
		TArray<int32> Path = {End};
		for (int32 Cell = Start.Cell; Cell != INDEX_NONE; Cell = MainDonor[Cell])
		{
			Path.Add(Cell);
			if (LakeOf[Cell] != INDEX_NONE)
			{
				River.LeavesLake = LakeOf[Cell];
				break;
			}
		}
		if (Path.Num() < 24 && River.LeavesLake == INDEX_NONE)
		{
			continue;
		}
		const int32 Id = Rivers.Num();
		for (int32 K = 1; K < Path.Num(); ++K)
		{
			int32 Near[8];
			const int32 Count = Grid.GetNeighbours(Path[K], Near);
			for (int32 N = 0; N < Count; ++N)
			{
				if (W.Receiver[Near[N]] == Path[K] && IsRiver(Near[N]) && Near[N] != MainDonor[Path[K]])
				{
					Starts.Add({Near[N], Id});
				}
			}
		}
		Algo::Reverse(Path);

		// Round off the grid's corners, then space the points evenly
		TArray<FVector3f> Line;
		TArray<float> Drains;
		for (const int32 Cell : Path)
		{
			Line.Add(Dirs[Cell]);
			Drains.Add(FMath::Min(Catchment[Cell], River.Catchment));
		}
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			const TArray<FVector3f> Old = Line;
			for (int32 K = 1; K + 1 < Line.Num(); ++K)
			{
				const int32 R = FMath::Min3(4, K, Line.Num() - 1 - K);
				FVector3f Sum = FVector3f::ZeroVector;
				for (int32 O = -R; O <= R; ++O)
				{
					Sum += Old[K + O];
				}
				Line[K] = Sum.GetUnsafeNormal();
			}
		}
		constexpr float Gap = 0.8f;
		float Along = 0, NextAt = 0;
		TArray<float> At;
		for (int32 K = 0; K + 1 < Line.Num(); ++K)
		{
			const float Length = FVector3f::Dist(Line[K], Line[K + 1]) * RadiusM;
			while (NextAt <= Along + Length)
			{
				const float T = Length > 0 ? (NextAt - Along) / Length : 0;
				FRiverPoint P;
				P.Dir = FMath::Lerp(Line[K], Line[K + 1], T).GetUnsafeNormal();
				const float Root = FMath::Sqrt(FMath::Lerp(Drains[K], Drains[K + 1], T));
				P.Width = 1.5f + 0.0145f * Root;
				P.Depth = 0.28f + 0.0021f * Root;
				River.Points.Add(P);
				At.Add(NextAt);
				NextAt += Gap;
			}
			Along += Length;
		}
		if (River.Points.Num() < 6)
		{
			continue;
		}
		// Reach a little way into whatever it ends in
		const int32 Last = River.Points.Num() - 1;
		if (Sea[End] || River.EndsInLake != INDEX_NONE)
		{
			const FVector3f Heading = (River.Points[Last].Dir - River.Points[FMath::Max(0, Last - 4)].Dir).GetSafeNormal();
			for (int32 K = 1; K <= 5; ++K)
			{
				FRiverPoint P = River.Points[Last];
				P.Dir = (P.Dir + Heading * (K * Gap / RadiusM)).GetUnsafeNormal();
				River.Points.Add(P);
				At.Add(At[Last] + K * Gap);
			}
		}

		float EndLevel = 0;
		if (River.EndsInLake != INDEX_NONE)
		{
			EndLevel = Lakes[River.EndsInLake].Level;
		}
		else if (River.Joins != INDEX_NONE)
		{
			float Best = MAX_flt;
			for (const FRiverPoint& P : Rivers[River.Joins].Points)
			{
				const float D = FVector3f::DistSquared(P.Dir, River.Points.Last().Dir);
				if (D < Best)
				{
					Best = D;
					EndLevel = P.Water;
				}
			}
		}
		// The surface stays just below the lowest bank and never rises on its way down
		const int32 Points = River.Points.Num();
		TArray<float> Level;
		Level.SetNum(Points);
		float Lowest = River.LeavesLake != INDEX_NONE ? Lakes[River.LeavesLake].Level : MAX_flt;
		TArray<int32> Disc;
		for (int32 K = 0; K < Points; ++K)
		{
			const FRiverPoint& P = River.Points[K];
			Grid.CellsInDisc(FVector(P.Dir), (P.Width / 2 + 0.8) * 100, Disc);
			float Ground = MAX_flt;
			for (const int32 Cell : Disc)
			{
				if (!Sea[Cell] && LakeOf[Cell] == INDEX_NONE)
				{
					Ground = FMath::Min(Ground, Height[Cell]);
				}
			}
			Lowest = K == 0 && River.LeavesLake != INDEX_NONE ? Lowest : FMath::Min(Lowest, Ground == MAX_flt ? Lowest : Ground - 0.12f);
			Level[K] = FMath::Max(Lowest, EndLevel);
		}
		for (int32 K = 0; K < Points; ++K)
		{
			const int32 R = FMath::Min3(8, K, Points - 1 - K);
			float Sum = 0;
			for (int32 O = -R; O <= R; ++O)
			{
				Sum += Level[K + O];
			}
			FRiverPoint& P = River.Points[K];
			P.Water = FMath::Max(Sum / (2 * R + 1), EndLevel);
			if (K > 0)
			{
				P.Water = FMath::Min(P.Water, River.Points[K - 1].Water);
			}
			// Narrow and shallow at a spring, and shallow again at fords so people can cross
			const float FromSource = River.LeavesLake != INDEX_NONE ? 1.f : SmoothStep01(-6, 22, At[K]);
			P.Width *= FMath::Lerp(0.45f, 1.f, FromSource) * (1 + 0.18f * Noise(P.Dir, 14, 700));
			P.Depth *= FMath::Lerp(0.5f, 1.f, FromSource);
			const float Period = 46 + 26 * TerragenHash::Unit(TerragenHash::Of(Id, Seed, 71));
			const float InPeriod = FMath::Frac(At[K] / Period + TerragenHash::Unit(TerragenHash::Of(Id, Seed, 72))) * Period;
			const float Ford = SmoothStep01(0, 3, InPeriod) * SmoothStep01(12, 9, InPeriod);
			P.Depth = FMath::Lerp(P.Depth, FMath::Min(P.Depth, 0.27f), Ford);
			P.Width *= 1 + 0.25f * Ford;
		}
		Rivers.Add(MoveTemp(River));
	}
}

void FTerragenWork::MakeVertices()
{
	// Which piece of which river is nearest to each cell, counting from the water's edge
	struct FPointRef
	{
		int32 River;
		int32 Index;
	};
	TArray<FPointRef> Refs;
	TArray<TPair<int32, int32>> Seeds;
	for (int32 R = 0; R < Rivers.Num(); ++R)
	{
		for (int32 K = 0; K < Rivers[R].Points.Num(); ++K)
		{
			Seeds.Add({CellAt(Rivers[R].Points[K].Dir), Refs.Num()});
			Refs.Add({R, K});
		}
	}
	const auto PointOf = [&](int32 Ref) -> const FRiverPoint& { return Rivers[Refs[Ref].River].Points[Refs[Ref].Index]; };
	TArray<int32> NearRiver;
	TArray<float> RiverEdge;
	constexpr float BankReach = 9;
	Spread(Seeds, BankReach + 1.5f, [&](int32 Cell, int32 Ref)
	{
		const FRiverPoint& P = PointOf(Ref);
		return FVector3f::Dist(Dirs[Cell], P.Dir) * RadiusM - P.Width / 2;
	}, NearRiver, RiverEdge);

	MeasureShore([&](int32 I) { return Sea[I] || LakeOf[I] != INDEX_NONE || RiverEdge[I] < 0; });

	Flow.SetNumZeroed(Dirs.Num());
	Each(Dirs.Num(), [&](int32 I)
	{
		if (NearRiver[I] == INDEX_NONE || RiverEdge[I] > 0 || Sea[I] || LakeOf[I] != INDEX_NONE)
		{
			return;
		}
		const TArray<FRiverPoint>& Points = Rivers[Refs[NearRiver[I]].River].Points;
		const int32 K = Refs[NearRiver[I]].Index;
		const FVector Along(Points[FMath::Min(K + 2, Points.Num() - 1)].Dir - Points[FMath::Max(K - 2, 0)].Dir);
		FVector N, U, V;
		FTerragenGrid::FaceAxes(I / (Grid.FaceCells * Grid.FaceCells), N, U, V);
		const FVector Dir(Dirs[I]);
		// Flow lies along the ground, so take the face axes along the ground too
		const FVector GU = (U - Dir * (U | Dir)).GetSafeNormal(), GV = (V - Dir * (V | Dir)).GetSafeNormal();
		const double Cross = GU | GV, X = Along | GU, Y = Along | GV;
		const double A = (X - Y * Cross) / (1 - Cross * Cross), B = (Y - X * Cross) / (1 - Cross * Cross);
		const double Turn = FMath::Frac(FMath::Atan2(B, A) / UE_DOUBLE_TWO_PI + 1);
		Flow[I] = uint8(1 + FMath::Clamp(FMath::RoundToInt32(Turn * 255), 0, 254));
	});

	const int32 Side = Grid.FaceVerts();
	const int32 NumVerts = Grid.NumVerts();
	VertHeight.SetNumUninitialized(NumVerts);
	VertWater.SetNumUninitialized(NumVerts);
	const float Bumps = 0.05f + 0.2f * Set.Ruggedness;
	Each(NumVerts, [&](int32 V)
	{
		const int32 Face = V / (Side * Side), X = V % Side, Y = V / Side % Side;
		int32 Cells[4];
		const int32 Count = Grid.GetVertCells(Face, X, Y, Cells);
		const FVector3f Dir(Grid.VertDir(Face, X, Y));
		float H = 0, Shore = 0, Water = Dry;
		bool bSea = false;
		int32 Lake = INDEX_NONE;
		for (int32 K = 0; K < Count; ++K)
		{
			H += Height[Cells[K]] / Count;
			Shore += ShoreDistance[Cells[K]] / Count;
			bSea |= Sea[Cells[K]] != 0;
			Lake = LakeOf[Cells[K]] != INDEX_NONE ? LakeOf[Cells[K]] : Lake;
		}
		// Small bumps, kept away from water so they cannot dam it
		H += Bumps * SmoothStep01(1.5f, 9, Shore) * (Noise(Dir, 7, 800) + 0.5f * Noise(Dir, 3.1f, 801) + 0.25f * Noise(Dir, 1.6f, 802));

		// Nearest river piece, measured to the line between its points
		float Edge = MAX_flt, W = 0, Half = 0, Deep = 0;
		for (int32 K = 0; K < Count; ++K)
		{
			if (NearRiver[Cells[K]] == INDEX_NONE)
			{
				continue;
			}
			const FPointRef Ref = Refs[NearRiver[Cells[K]]];
			const TArray<FRiverPoint>& Points = Rivers[Ref.River].Points;
			for (int32 S = FMath::Max(Ref.Index - 1, 0); S <= FMath::Min(Ref.Index, Points.Num() - 2); ++S)
			{
				const FRiverPoint &A = Points[S], &B = Points[S + 1];
				const FVector3f Step = B.Dir - A.Dir;
				const float T = FMath::Clamp(((Dir - A.Dir) | Step) / FMath::Max(Step.SizeSquared(), 1e-16f), 0.f, 1.f);
				const float HalfHere = FMath::Lerp(A.Width, B.Width, T) / 2;
				const float EdgeHere = FVector3f::Dist(Dir, A.Dir + Step * T) * RadiusM - HalfHere;
				if (EdgeHere < Edge)
				{
					Edge = EdgeHere;
					Half = HalfHere;
					W = FMath::Lerp(A.Water, B.Water, T);
					Deep = FMath::Lerp(A.Depth, B.Depth, T);
				}
			}
		}
		if (Edge < BankReach)
		{
			if (Edge < 0)
			{
				const float Across = 1 + Edge / Half;
				const float Bed = W - Deep * FMath::Pow(1 - Across * Across, 0.7f) - 0.03f;
				H = bSea || Lake != INDEX_NONE ? FMath::Min(H, Bed) : Bed;
			}
			else if (!bSea && Lake == INDEX_NONE)
			{
				const float Cut = W + 0.08f + Edge * (0.45f + 0.35f * Set.Ruggedness);
				H = FMath::Min(H, Cut);
				H = Edge < 2.4f ? FMath::Max(H, W + FMath::Min(0.05f + Edge * 0.1f, 0.15f)) : H;
			}
		}

		if (Edge < 0)
		{
			Water = W;
		}
		if (Lake != INDEX_NONE && H < Lakes[Lake].Level)
		{
			Water = FMath::Max(Water, Lakes[Lake].Level);
		}
		if (bSea && H < 0)
		{
			Water = FMath::Max(Water, 0.f);
		}
		VertHeight[V] = H;
		VertWater[V] = Water;
	});

	// Carry the water surface in under its banks, so the shoreline is wherever the ground rises through it.
	// The first ring must hold the water in; later rings are only for coarse detail levels.
	const auto CopyShared = [&](TArray<float>& Field)
	{
		for (int32 Face = 0; Face < 6; ++Face)
		{
			for (int32 I = 0; I < Side; ++I)
			{
				for (const FIntPoint P : {FIntPoint(I, 0), FIntPoint(I, Side - 1), FIntPoint(0, I), FIntPoint(Side - 1, I)})
				{
					Field[Grid.VertIndex(Face, P.X, P.Y)] = Field[Grid.CanonicalVert(Face, P.X, P.Y)];
				}
			}
		}
	};
	CopyShared(VertHeight);
	CopyShared(VertWater);
	for (int32 Ring = 0; Ring < 5; ++Ring)
	{
		const TArray<float> OldWater = VertWater;
		Each(NumVerts, [&](int32 V)
		{
			if (OldWater[V] != Dry)
			{
				return;
			}
			const int32 Face = V / (Side * Side), X = V % Side, Y = V / Side % Side;
			float Highest = Dry;
			for (int32 K = 0; K < 9; ++K)
			{
				Highest = FMath::Max(Highest, OldWater[Grid.VertIndexWrapped(Face, X + K % 3 - 1, Y + K / 3 - 1)]);
			}
			if (Highest != Dry && (Ring == 0 || VertHeight[V] >= Highest))
			{
				VertWater[V] = Highest;
				VertHeight[V] = Ring == 0 ? FMath::Max(VertHeight[V], Highest + 0.04f) : VertHeight[V];
			}
		});
		CopyShared(VertHeight);
		CopyShared(VertWater);
	}
}

#include "TerragenPathfinder.h"

namespace
{
	/** Reused between searches, so that a search only touches the cells it looks at */
	struct FScratch
	{
		struct FNode
		{
			float Cost = 0;
			uint32 Search = 0;
			int32 From = INDEX_NONE;
			bool bDone = false;
		};
		/** Only where a search has been. For every cell of the largest planet it would be 1.6 GB. */
		static constexpr int32 PieceBits = 12;
		TArray<TUniquePtr<FNode[]>> Pieces;
		int32 Used = 0;
		uint32 Search = 0;

		FNode& At(int32 Cell)
		{
			TUniquePtr<FNode[]>& Piece = Pieces[Cell >> PieceBits];
			if (!Piece)
			{
				Piece = MakeUnique<FNode[]>(1 << PieceBits);
				++Used;
			}
			return Piece[Cell & ((1 << PieceBits) - 1)];
		}
	};
	/** 64 MB. A search that needed more does not keep it. */
	constexpr int32 MostPieces = 1024;

	FCriticalSection GScratchLock;
	TArray<TUniquePtr<FScratch>> GScratch;

	struct FOpen
	{
		float Estimate;
		float Cost;
		int32 Cell;
		bool operator<(const FOpen& Other) const { return Estimate < Other.Estimate; }
	};
}

FTerragenPathfinder::FResult FTerragenPathfinder::Find(const FTerragenWalkMap& Map, const FBlocked& Blocked, int32 From, int32 To)
{
	FResult Out;
	const double Start = FPlatformTime::Seconds();
	const FTerragenGrid& Grid = Map.Grid;
	// The region number answers "is there any way at all?" without searching
	if (!CanStand(Map, Blocked, From) || !CanStand(Map, Blocked, To) || Map.Get(From).Region != Map.Get(To).Region)
	{
		return Out;
	}
	TUniquePtr<FScratch> S;
	{
		FScopeLock Lock(&GScratchLock);
		S = GScratch.Num() > 0 ? GScratch.Pop() : MakeUnique<FScratch>();
	}
	if (const int32 Num = ((Grid.NumCells() - 1) >> FScratch::PieceBits) + 1; S->Pieces.Num() != Num)
	{
		S->Pieces.Reset();
		S->Pieces.SetNum(Num);
		S->Used = 0;
		S->Search = 0;
	}
	const uint32 Search = ++S->Search;
	const float Metres = float(Grid.Radius / 100);
	const FVector Goal = Grid.CellDir(To);
	const bool bNoBlocks = Blocked.IsEmpty();
	// Leaning towards the goal makes paths up to a few percent longer and searches many times faster
	const auto Left = [&](const FVector& Dir) { return float(2 * FMath::Asin(FMath::Min(FVector::Dist(Dir, Goal) / 2, 1.0))) * Metres * 1.5f; };
	TArray<FOpen> Open;
	Open.HeapPush({Left(Grid.CellDir(From)), 0, From});
	S->At(From) = {0, Search, INDEX_NONE, false};
	while (Open.Num() > 0)
	{
		FOpen Next;
		Open.HeapPop(Next, EAllowShrinking::No);
		FScratch::FNode& Here = S->At(Next.Cell);
		if (Here.bDone)
		{
			continue;
		}
		Here.bDone = true;
		++Out.Looked;
		if (Next.Cell == To)
		{
			Out.bFound = true;
			break;
		}
		int32 Near[8];
		const int32 Count = Grid.GetNeighbours(Next.Cell, Near);
		const FVector Dir = Grid.CellDir(Next.Cell);
		const uint8 Effort = Map.Get(Next.Cell).Cost;
		FTerragenWalkCell Cells[8];
		bool bFree[8];
		for (int32 K = 0; K < Count; ++K)
		{
			Cells[K] = Map.Get(Near[K]);
			bFree[K] = Cells[K].IsWalkable() && (bNoBlocks || !Blocked.Contains(Near[K]));
		}
		for (int32 K = 0; K < Count; ++K)
		{
			const int32 Cell = Near[K];
			if (!bFree[K])
			{
				continue;
			}
			if (K >= 4)
			{
				// Diagonal steps must not cut the corner of something blocked: both cells beside the step have to be free
				bool bCuts = false;
				if (Count == 8 && Near[0] == Next.Cell + 1 && Near[1] == Next.Cell - 1 && Near[2] == Next.Cell + Grid.FaceCells && Near[3] == Next.Cell - Grid.FaceCells)
				{
					bCuts = !bFree[(K & 1) ? 1 : 0] || !bFree[K < 6 ? 2 : 3];
				}
				else
				{
					int32 Around[8];
					const int32 NumAround = Grid.GetNeighbours(Cell, Around);
					for (int32 A = 0; A < 4 && !bCuts; ++A)
					{
						for (int32 B = 0; B < FMath::Min(4, NumAround); ++B)
						{
							bCuts |= Near[A] == Around[B] && !bFree[A];
						}
					}
				}
				if (bCuts)
				{
					continue;
				}
			}
			const FVector NearDir = Grid.CellDir(Cell);
			const float Cost = Next.Cost + float(FVector::Dist(Dir, NearDir)) * Metres * (Effort + Cells[K].Cost) / 20;
			FScratch::FNode& Node = S->At(Cell);
			if (Node.Search != Search || (!Node.bDone && Cost < Node.Cost))
			{
				Node = {Cost, Search, Next.Cell, false};
				Open.HeapPush({Cost + Left(NearDir), Cost, Cell});
			}
		}
	}
	if (Out.bFound)
	{
		for (int32 Cell = To; Cell != INDEX_NONE; Cell = S->At(Cell).From)
		{
			Out.Length += Out.Cells.Num() > 0 ? float(FVector::Dist(Grid.CellDir(Cell), Grid.CellDir(Out.Cells.Last()))) * Metres : 0;
			Out.Cells.Add(Cell);
		}
		Algo::Reverse(Out.Cells);
	}
	if (S->Used <= MostPieces)
	{
		FScopeLock Lock(&GScratchLock);
		GScratch.Add(MoveTemp(S));
	}
	Out.Milliseconds = (FPlatformTime::Seconds() - Start) * 1000;
	return Out;
}

bool FTerragenPathfinder::IsStraightClear(const FTerragenWalkMap& Map, const FBlocked& Blocked, const FVector& FromDir, const FVector& ToDir)
{
	const double Distance = FVector::Dist(FromDir, ToDir) * Map.Grid.Radius;
	const int32 Steps = FMath::CeilToInt32(Distance / 20);
	const FVector Side = (FromDir ^ ToDir).GetSafeNormal() * (22 / Map.Grid.Radius);
	for (int32 I = 1; I <= Steps; ++I)
	{
		const FVector Dir = FMath::Lerp(FromDir, ToDir, double(I) / Steps);
		if (!CanStand(Map, Blocked, Map.Grid.CellAtDir((Dir + Side).GetSafeNormal())) || !CanStand(Map, Blocked, Map.Grid.CellAtDir((Dir - Side).GetSafeNormal())))
		{
			return false;
		}
	}
	return true;
}

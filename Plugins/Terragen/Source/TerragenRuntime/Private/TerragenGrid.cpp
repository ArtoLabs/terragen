#include "TerragenGrid.h"

#include "Algo/Sort.h"

namespace
{
	struct FFaceAxes
	{
		FVector N, U, V;
	};

	// U x V = N on every face, so all tiles share one triangle order
	const FFaceAxes GFaces[6] = {
		{FVector(1, 0, 0), FVector(0, 1, 0), FVector(0, 0, 1)},
		{FVector(-1, 0, 0), FVector(0, -1, 0), FVector(0, 0, 1)},
		{FVector(0, 1, 0), FVector(-1, 0, 0), FVector(0, 0, 1)},
		{FVector(0, -1, 0), FVector(1, 0, 0), FVector(0, 0, 1)},
		{FVector(0, 0, 1), FVector(1, 0, 0), FVector(0, 1, 0)},
		{FVector(0, 0, -1), FVector(1, 0, 0), FVector(0, -1, 0)},
	};

	/** Where a step over one side of a face lands. */
	struct FEdgeLink
	{
		int32 Face = 0;
		bool bPerpIsX = false;
		bool bPerpHigh = false;
		bool bFlip = false;
	};

	enum ESide
	{
		PlusU,
		MinusU,
		PlusV,
		MinusV
	};

	struct FEdgeLinks
	{
		FEdgeLink Links[6][4];

		FEdgeLinks()
		{
			for (int32 F = 0; F < 6; ++F)
			{
				const FVector Outs[4] = {GFaces[F].U, -GFaces[F].U, GFaces[F].V, -GFaces[F].V};
				for (int32 S = 0; S < 4; ++S)
				{
					FEdgeLink& L = Links[F][S];
					while (GFaces[L.Face].N != Outs[S])
					{
						++L.Face;
					}
					const FFaceAxes& G = GFaces[L.Face];
					const FVector Back = GFaces[F].N;
					const FVector Along = S < 2 ? GFaces[F].V : GFaces[F].U;
					L.bPerpIsX = Back == G.U || Back == -G.U;
					L.bPerpHigh = L.bPerpIsX ? Back == G.U : Back == G.V;
					L.bFlip = L.bPerpIsX ? Along == -G.V : Along == -G.U;
				}
			}
		}
	};

	const FEdgeLink& GetLink(int32 Face, int32 Side)
	{
		static const FEdgeLinks Table;
		return Table.Links[Face][Side];
	}
}

FTerragenGrid::FTerragenGrid(double InRadius, int32 InLeafLevel)
	: Radius(InRadius), LeafLevel(FMath::Clamp(InLeafLevel, 0, MaxLeafLevel)), FaceCells(TileCells << LeafLevel), FaceTiles(1 << LeafLevel)
{
	TSharedPtr<TArray<double>, ESPMode::ThreadSafe> Table = MakeShared<TArray<double>, ESPMode::ThreadSafe>();
	Table->SetNumUninitialized(2 * FaceCells + 1);
	for (int32 I = 0; I <= 2 * FaceCells; ++I)
	{
		// Exact at both ends and symmetrical, so shared edges come out the same from either face
		const int32 FromMiddle = I - FaceCells;
		(*Table)[I] = FMath::Abs(FromMiddle) == FaceCells ? double(FMath::Sign(FromMiddle)) : FMath::Tan(double(FromMiddle) / FaceCells * UE_DOUBLE_PI / 4);
	}
	TanTable = Table;
}

int32 FTerragenGrid::LeafLevelFor(double InRadius)
{
	int32 Level = 0;
	while (Level < MaxLeafLevel && InRadius * UE_DOUBLE_HALF_PI / (TileCells << Level) >= 100.0)
	{
		++Level;
	}
	return Level;
}

void FTerragenGrid::FaceAxes(int32 Face, FVector& Normal, FVector& AxisU, FVector& AxisV)
{
	Normal = GFaces[Face].N;
	AxisU = GFaces[Face].U;
	AxisV = GFaces[Face].V;
}

FVector FTerragenGrid::FaceDir(int32 Face, double U, double V)
{
	const FFaceAxes& F = GFaces[Face];
	return (F.N + F.U * FMath::Tan(U * UE_DOUBLE_PI / 4) + F.V * FMath::Tan(V * UE_DOUBLE_PI / 4)).GetUnsafeNormal();
}

void FTerragenGrid::LocateDir(const FVector& Dir, int32& Face, double& U, double& V)
{
	const FVector A = Dir.GetAbs();
	if (A.X >= A.Y && A.X >= A.Z)
	{
		Face = Dir.X >= 0 ? 0 : 1;
	}
	else if (A.Y >= A.Z)
	{
		Face = Dir.Y >= 0 ? 2 : 3;
	}
	else
	{
		Face = Dir.Z >= 0 ? 4 : 5;
	}
	const FFaceAxes& F = GFaces[Face];
	const double Along = FMath::Max(Dir | F.N, UE_DOUBLE_SMALL_NUMBER);
	U = FMath::Atan((Dir | F.U) / Along) * 4 / UE_DOUBLE_PI;
	V = FMath::Atan((Dir | F.V) / Along) * 4 / UE_DOUBLE_PI;
}

FVector FTerragenGrid::CellDir(int32 Face, int32 X, int32 Y) const
{
	const FFaceAxes& F = GFaces[Face];
	return (F.N + F.U * Tan(2 * X + 1) + F.V * Tan(2 * Y + 1)).GetUnsafeNormal();
}

FVector FTerragenGrid::VertDir(int32 Face, int32 X, int32 Y) const
{
	const FFaceAxes& F = GFaces[Face];
	return (F.N + F.U * Tan(2 * X) + F.V * Tan(2 * Y)).GetUnsafeNormal();
}

void FTerragenGrid::Locate(const FVector& Dir, int32& Face, int32& X, int32& Y, double& FracX, double& FracY) const
{
	double U, V;
	LocateDir(Dir, Face, U, V);
	const double GX = (U + 1) * 0.5 * FaceCells;
	const double GY = (V + 1) * 0.5 * FaceCells;
	X = FMath::Clamp(FMath::FloorToInt32(GX), 0, FaceCells - 1);
	Y = FMath::Clamp(FMath::FloorToInt32(GY), 0, FaceCells - 1);
	FracX = FMath::Clamp(GX - X, 0.0, 1.0);
	FracY = FMath::Clamp(GY - Y, 0.0, 1.0);
}

int32 FTerragenGrid::CellAtDir(const FVector& Dir) const
{
	int32 Face, X, Y;
	double FX, FY;
	Locate(Dir, Face, X, Y, FX, FY);
	return CellIndex(Face, X, Y);
}

double FTerragenGrid::CellArea(int32 X, int32 Y) const
{
	const double A = Tan(2 * X + 1), B = Tan(2 * Y + 1);
	const double Step = UE_DOUBLE_HALF_PI / FaceCells;
	const double RadiusM = Radius / 100;
	return RadiusM * RadiusM * Step * Step * (1 + A * A) * (1 + B * B) / FMath::Pow(1 + A * A + B * B, 1.5);
}

int32 FTerragenGrid::CellIndexWrapped(int32 Face, int32 X, int32 Y) const
{
	const int32 N = FaceCells;
	const bool bOutX = X < 0 || X >= N, bOutY = Y < 0 || Y >= N;
	if (!bOutX && !bOutY)
	{
		return CellIndex(Face, X, Y);
	}
	if (bOutX && bOutY)
	{
		return INDEX_NONE;
	}
	const FEdgeLink& L = GetLink(Face, bOutX ? (X < 0 ? MinusU : PlusU) : (Y < 0 ? MinusV : PlusV));
	const int32 Over = bOutX ? (X < 0 ? -X - 1 : X - N) : (Y < 0 ? -Y - 1 : Y - N);
	const int32 Along = bOutX ? Y : X;
	const int32 Perp = L.bPerpHigh ? N - 1 - Over : Over;
	const int32 Side = L.bFlip ? N - 1 - Along : Along;
	return L.bPerpIsX ? CellIndex(L.Face, Perp, Side) : CellIndex(L.Face, Side, Perp);
}

int32 FTerragenGrid::GetNeighbours(int32 Cell, int32 (&Out)[8]) const
{
	const int32 N = FaceCells;
	int32 Face, X, Y;
	SplitCell(Cell, Face, X, Y);
	if (X > 0 && X < N - 1 && Y > 0 && Y < N - 1)
	{
		Out[0] = Cell + 1;
		Out[1] = Cell - 1;
		Out[2] = Cell + N;
		Out[3] = Cell - N;
		Out[4] = Cell + N + 1;
		Out[5] = Cell + N - 1;
		Out[6] = Cell - N + 1;
		Out[7] = Cell - N - 1;
		return 8;
	}
	static const int32 DX[8] = {1, -1, 0, 0, 1, -1, 1, -1};
	static const int32 DY[8] = {0, 0, 1, -1, 1, 1, -1, -1};
	int32 Count = 0;
	for (int32 K = 0; K < 8; ++K)
	{
		const int32 C = CellIndexWrapped(Face, X + DX[K], Y + DY[K]);
		if (C != INDEX_NONE)
		{
			Out[Count++] = C;
		}
	}
	return Count;
}

void FTerragenGrid::CellsInDisc(const FVector& Dir, double Distance, TArray<int32>& Out) const
{
	Out.Reset();
	Out.Add(CellAtDir(Dir));
	const double MaxChord = Distance / Radius;
	TSet<int32> Seen;
	Seen.Add(Out[0]);
	for (int32 I = 0; I < Out.Num(); ++I)
	{
		int32 Near[8];
		const int32 Count = GetNeighbours(Out[I], Near);
		for (int32 K = 0; K < Count; ++K)
		{
			if (!Seen.Contains(Near[K]))
			{
				Seen.Add(Near[K]);
				if (FVector::DistSquared(CellDir(Near[K]), Dir) <= MaxChord * MaxChord)
				{
					Out.Add(Near[K]);
				}
			}
		}
	}
}

int32 FTerragenGrid::FromId(const FTerragenCellId& Id) const
{
	if (!Id.IsValid() || Id.Level() != LeafLevel || Id.Face() > 5 || Id.X() >= FaceCells || Id.Y() >= FaceCells)
	{
		return INDEX_NONE;
	}
	return CellIndex(Id.Face(), Id.X(), Id.Y());
}

int32 FTerragenGrid::CanonicalVert(int32 Face, int32 X, int32 Y) const
{
	const int32 N = FaceCells;
	int32 BestFace = Face, BestX = X, BestY = Y;
	const auto Try = [&](int32 Side, int32 Along)
	{
		const FEdgeLink& L = GetLink(Face, Side);
		if (L.Face < BestFace)
		{
			const int32 Perp = L.bPerpHigh ? N : 0;
			const int32 Other = L.bFlip ? N - Along : Along;
			BestFace = L.Face;
			BestX = L.bPerpIsX ? Perp : Other;
			BestY = L.bPerpIsX ? Other : Perp;
		}
	};
	if (X == 0) { Try(MinusU, Y); }
	if (X == N) { Try(PlusU, Y); }
	if (Y == 0) { Try(MinusV, X); }
	if (Y == N) { Try(PlusV, X); }
	return VertIndex(BestFace, BestX, BestY);
}

int32 FTerragenGrid::GetVertCells(int32 Face, int32 X, int32 Y, int32 (&Out)[4]) const
{
	int32 Count = 0;
	for (int32 K = 0; K < 4; ++K)
	{
		const int32 C = CellIndexWrapped(Face, X - (K & 1), Y - (K >> 1));
		if (C != INDEX_NONE)
		{
			Out[Count++] = C;
		}
	}
	Algo::Sort(TArrayView<int32>(Out, Count));
	return Count;
}

int32 FTerragenGrid::VertIndexWrapped(int32 Face, int32 X, int32 Y) const
{
	const int32 N = FaceCells;
	const bool bOutX = X < 0 || X > N, bOutY = Y < 0 || Y > N;
	if (!bOutX && !bOutY)
	{
		return VertIndex(Face, X, Y);
	}
	if (bOutX && bOutY)
	{
		return VertIndex(Face, FMath::Clamp(X, 0, N), FMath::Clamp(Y, 0, N));
	}
	const FEdgeLink& L = GetLink(Face, bOutX ? (X < 0 ? MinusU : PlusU) : (Y < 0 ? MinusV : PlusV));
	const int32 Over = bOutX ? (X < 0 ? -X : X - N) : (Y < 0 ? -Y : Y - N);
	const int32 Along = bOutX ? Y : X;
	const int32 Perp = L.bPerpHigh ? N - Over : Over;
	const int32 Side = L.bFlip ? N - Along : Along;
	return L.bPerpIsX ? VertIndex(L.Face, Perp, Side) : VertIndex(L.Face, Side, Perp);
}

void FTerragenGrid::SplitTile(int32 Tile, int32& Face, int32& Level, int32& X, int32& Y)
{
	Level = 0;
	while (Tile >= LevelStart(Level + 1))
	{
		++Level;
	}
	Tile -= LevelStart(Level);
	X = Tile & ((1 << Level) - 1);
	Tile >>= Level;
	Y = Tile & ((1 << Level) - 1);
	Face = Tile >> Level;
}

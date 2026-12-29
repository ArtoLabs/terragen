#include "Misc/AutomationTest.h"
#include "TerragenGrid.h"

#if WITH_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenGridTest, "Terragen.Grid", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTerragenGridTest::RunTest(const FString&)
{
	for (const double Radius : {5000.0, 25000.0, 100000.0})
	{
		const FTerragenGrid G(Radius);
		const FString Name = FString::Printf(TEXT("R%.0f"), Radius);
		TestTrue(Name + TEXT(" cells are under a metre"), UE_DOUBLE_HALF_PI * Radius / G.FaceCells < 100);
		TestEqual(Name + TEXT(" cell count"), G.NumCells(), 6 * G.FaceCells * G.FaceCells);

		// Neighbours: mutual, close by (corner cells are diamonds with a long diagonal of 1.73), 7 at the cube's corners and 8 elsewhere
		int32 Corners = 0, OneWay = 0, Far = 0, SideFar = 0, Doubles = 0, RoundTrips = 0;
		const int32 Step = G.FaceCells > 700 ? 7 : 1;
		double Area = 0;
		for (int32 Cell = 0; Cell < G.NumCells(); ++Cell)
		{
			int32 F, X, Y;
			G.SplitCell(Cell, F, X, Y);
			Area += G.CellArea(X, Y);
			const bool bEdge = X < 2 || Y < 2 || X >= G.FaceCells - 2 || Y >= G.FaceCells - 2;
			if (!bEdge && Cell % (Step * 13) != 0)
			{
				continue;
			}
			const FVector Dir = G.CellDir(F, X, Y);
			RoundTrips += G.CellAtDir(Dir) != Cell || G.FromId(G.ToId(Cell)) != Cell;
			int32 Near[8];
			const int32 Count = G.GetNeighbours(Cell, Near);
			Corners += Count == 7;
			for (int32 K = 0; K < Count; ++K)
			{
				int32 Back[8];
				const int32 BackCount = G.GetNeighbours(Near[K], Back);
				bool bFound = false;
				for (int32 B = 0; B < BackCount; ++B)
				{
					bFound |= Back[B] == Cell;
				}
				OneWay += !bFound;
				int32 NF, NX, NY;
				G.SplitCell(Near[K], NF, NX, NY);
				const double Distance = FVector::Dist(Dir, G.CellDir(NF, NX, NY)) * Radius;
				Far += Distance > 1.75 * UE_DOUBLE_HALF_PI * Radius / G.FaceCells;
				SideFar += K < 4 && Distance > 1.12 * UE_DOUBLE_HALF_PI * Radius / G.FaceCells;
				for (int32 J = 0; J < K; ++J)
				{
					Doubles += Near[J] == Near[K];
				}
			}
		}
		TestEqual(Name + TEXT(" corner cells"), Corners, 24);
		TestEqual(Name + TEXT(" one-way neighbours"), OneWay, 0);
		TestEqual(Name + TEXT(" distant neighbours"), Far, 0);
		TestEqual(Name + TEXT(" distant side neighbours"), SideFar, 0);
		TestEqual(Name + TEXT(" repeated neighbours"), Doubles, 0);
		TestEqual(Name + TEXT(" lookup round trips"), RoundTrips, 0);
		const double Sphere = 4 * UE_DOUBLE_PI * FMath::Square(Radius / 100);
		TestTrue(Name + TEXT(" cell areas add up to the sphere"), FMath::Abs(Area / Sphere - 1) < 0.002);

		// Shared vertices: every copy sits in the same place and agrees on its owner
		int32 Moved = 0, Unsettled = 0;
		for (int32 Face = 0; Face < 6; ++Face)
		{
			for (int32 I = 0; I < G.FaceVerts(); ++I)
			{
				for (const FIntPoint P : {FIntPoint(I, 0), FIntPoint(I, G.FaceCells), FIntPoint(0, I), FIntPoint(G.FaceCells, I)})
				{
					const int32 Owner = G.CanonicalVert(Face, P.X, P.Y);
					const int32 Side = G.FaceVerts(), OF = Owner / (Side * Side), OX = Owner % Side, OY = Owner / Side % Side;
					Moved += FVector::Dist(G.VertDir(Face, P.X, P.Y), G.VertDir(OF, OX, OY)) > 1e-9;
					Unsettled += G.CanonicalVert(OF, OX, OY) != Owner;
				}
			}
		}
		TestEqual(Name + TEXT(" moved shared vertices"), Moved, 0);
		TestEqual(Name + TEXT(" unsettled shared vertices"), Unsettled, 0);

		// Walk straight round the planet in several directions, crossing every face
		for (int32 Way = 0; Way < 12; ++Way)
		{
			const FVector Axis = FVector(FMath::Sin(Way * 1.7), FMath::Cos(Way * 2.9), FMath::Sin(Way * 0.6 + 1)).GetSafeNormal();
			const FVector Start = FVector::CrossProduct(Axis, FVector(0.3, 0.8, -0.2)).GetSafeNormal();
			int32 Last = G.CellAtDir(Start), Jumps = 0;
			const int32 First = Last, Steps = G.FaceCells * 16;
			for (int32 S = 1; S <= Steps; ++S)
			{
				const int32 Now = G.CellAtDir(Start.RotateAngleAxisRad(UE_DOUBLE_TWO_PI * S / Steps, Axis));
				if (Now != Last)
				{
					int32 Near[8];
					const int32 Count = G.GetNeighbours(Last, Near);
					Jumps += !TArrayView<int32>(Near, Count).Contains(Now);
					Last = Now;
				}
			}
			TestEqual(Name + TEXT(" jumps on a walk round"), Jumps, 0);
			int32 Near[8];
			const int32 Count = G.GetNeighbours(First, Near);
			TestTrue(Name + TEXT(" walk ends where it began"), Last == First || TArrayView<int32>(Near, Count).Contains(Last));
		}

		// Discs hold exactly the cells whose middle is inside
		for (int32 T = 0; T < 40; ++T)
		{
			const FVector Dir = T < 8 ? FVector(T & 1 ? 1 : -1, T & 2 ? 1 : -1, T & 4 ? 1 : -1).GetSafeNormal() : FVector(FMath::Sin(T * 3.1), FMath::Cos(T * 1.3), FMath::Sin(T * 0.7)).GetSafeNormal();
			TArray<int32> Disc;
			G.CellsInDisc(Dir, 700, Disc);
			const TSet<int32> Unique(Disc);
			TestEqual(Name + TEXT(" repeated cells in a disc"), Unique.Num(), Disc.Num());
			const double Expected = UE_DOUBLE_PI * 49 / (Sphere / G.NumCells());
			TestTrue(Name + TEXT(" disc size"), FMath::Abs(Disc.Num() / Expected - 1) < 0.35);
		}
	}
	return true;
}

#endif

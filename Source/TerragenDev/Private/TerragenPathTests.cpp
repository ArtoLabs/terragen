#include "Misc/AutomationTest.h"
#include "TerragenDevTools.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/ParallelFor.h"
#include "TerragenPathfinder.h"

// A path exists between any two cells with the same region number, including across the faces of the cube
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenPathTest, "Terragen.Paths", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenPathTest::RunTest(const FString&)
{
	const FTerragenGeneratorResult Result = TerragenGenerator::Run(TerragenDev::StandInInput(2, 250), [](float, const TCHAR*) { return true; });
	if (!TestTrue(TEXT("Made a planet"), Result.Data.IsValid()))
	{
		return false;
	}
	FTerragenWalkMap Map;
	Map.Grid = Result.Data->Grid;
	Map.Chunks = Result.Data->Walk;
	const FTerragenGrid& Grid = Map.Grid;

	FRandomStream Random(12);
	const auto Pick = [&](int32 Region)
	{
		for (;;)
		{
			const int32 Cell = Random.RandHelper(Grid.NumCells());
			if (Map.IsWalkable(Cell) && (Region < 0 || Map.Get(Cell).Region == Region))
			{
				return Cell;
			}
		}
	};
	// Any two places on the planet, and errands of up to 150 m
	for (const bool bFar : {true, false})
	{
		TArray<TPair<int32, int32>> Trips;
		while (Trips.Num() < (bFar ? 120 : 600))
		{
			const int32 From = Pick(-1), Region = Map.Get(From).Region;
			const int32 To = bFar ? Pick(Region) : Grid.CellAtDir((Grid.CellDir(From) * Grid.Radius + Random.VRand() * Random.FRandRange(500, 15000)).GetSafeNormal());
			if (Map.IsWalkable(To) && Map.Get(To).Region == Region)
			{
				Trips.Add({From, To});
			}
		}
		TArray<FTerragenPathfinder::FResult> Results;
		Results.SetNum(Trips.Num());
		const FTerragenPathfinder::FBlocked None;
		const double Start = FPlatformTime::Seconds();
		ParallelFor(Trips.Num(), [&](int32 I) { Results[I] = FTerragenPathfinder::Find(Map, None, Trips[I].Key, Trips[I].Value); });
		const double Seconds = FPlatformTime::Seconds() - Start;

		int32 Missing = 0, Broken = 0, FaceChanges = 0;
		TArray<double> Times;
		double Looked = 0, Length = 0;
		for (int32 I = 0; I < Trips.Num(); ++I)
		{
			const TArray<int32>& Cells = Results[I].Cells;
			Missing += !Results[I].bFound;
			Broken += Results[I].bFound && (Cells[0] != Trips[I].Key || Cells.Last() != Trips[I].Value);
			for (int32 K = 1; K < Cells.Num(); ++K)
			{
				int32 Near[8];
				const int32 Count = Grid.GetNeighbours(Cells[K - 1], Near);
				Broken += !Map.IsWalkable(Cells[K]) || !MakeArrayView(Near, Count).Contains(Cells[K]);
				FaceChanges += Cells[K] / (Grid.FaceCells * Grid.FaceCells) != Cells[K - 1] / (Grid.FaceCells * Grid.FaceCells);
			}
			Times.Add(Results[I].Milliseconds);
			Looked += Results[I].Looked;
			Length += Results[I].Length;
		}
		Times.Sort();
		AddInfo(FString::Printf(TEXT("%d %s trips: average path %.0f m, %.0f cells looked at. Usual %.2f ms, slowest 5%% over %.1f ms, slowest %.1f ms. %.0f ns per cell. All in %.2f s. Face edges crossed %d times"),
			Trips.Num(), bFar ? TEXT("far") : TEXT("near"), Length / Trips.Num(), Looked / Trips.Num(), Times[Times.Num() / 2], Times[Times.Num() * 95 / 100], Times.Last(), Algo::Accumulate(Times, 0.0) * 1e6 / Looked, Seconds, FaceChanges));
		TestEqual(TEXT("Trips with no path"), Missing, 0);
		TestEqual(TEXT("Broken steps"), Broken, 0);
	}
	return true;
}

#endif

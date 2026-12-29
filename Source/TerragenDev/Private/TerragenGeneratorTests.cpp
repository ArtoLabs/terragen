#include "Misc/AutomationTest.h"
#include "TerragenDevTools.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

namespace
{
	FTerragenGeneratorResult Make(const FTerragenGeneratorInput& Input)
	{
		return TerragenGenerator::Run(Input, [](float, const TCHAR*) { return true; });
	}

	/** Adds biomes with climates of their own until there are this many */
	void AddBiomes(FTerragenGeneratorInput& In, int32 Count)
	{
		for (int32 B = In.Biomes.Num(); B < Count; ++B)
		{
			FTerragenGeneratorBiome New = In.Biomes[0];
			New.Name = FString::Printf(TEXT("Biome%d"), B);
			New.Temperature = FFloatInterval(B * 0.15f, B * 0.15f + 0.3f);
			New.Moisture = FFloatInterval(B % 2 * 0.5f, B % 2 * 0.5f + 0.5f);
			for (int32 K = 0; K < 3; ++K)
			{
				New.Slices[K] = uint8(B * 3 + K);
			}
			In.Biomes.Add(New);
		}
	}

	void Expect(FAutomationTestBase& Test, const FString& Name, const FTerragenGeneratorResult& Result)
	{
		for (const FString& Error : Result.Errors)
		{
			Test.AddError(Name + TEXT(": ") + Error);
		}
		Test.TestTrue(Name + TEXT(" made a planet"), Result.Data.IsValid());
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTerragenSeedTest, "Terragen.Generate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FTerragenSeedTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Case : {TEXT("Usual"), TEXT("Tiny"), TEXT("Dry"), TEXT("Drowned"), TEXT("Sharp"), TEXT("Smooth"), TEXT("Soaked"), TEXT("OneBiome"), TEXT("ManyBiomes"), TEXT("Uneven")})
	{
		Names.Add(Case);
		Commands.Add(Case);
	}
}

bool FTerragenSeedTest::RunTest(const FString& Case)
{
	FTerragenGeneratorInput In = TerragenDev::StandInInput(11, 110);
	FTerragenPlanetSettings& S = In.Settings;
	S.Relief = 16;
	S.BiomePatchSize = 80;
	if (Case == TEXT("Usual")) { In = TerragenDev::StandInInput(5, 250); }
	else if (Case == TEXT("Tiny")) { S.Radius = 50; S.Relief = 6; }
	else if (Case == TEXT("Dry")) { S.WaterCoverage = S.Rivers = S.Lakes = 0; }
	else if (Case == TEXT("Drowned")) { S.WaterCoverage = 0.85f; }
	else if (Case == TEXT("Sharp")) { S.Ruggedness = 1; S.Relief = 40; S.Erosion = 0; }
	else if (Case == TEXT("Smooth")) { S.Ruggedness = 0; S.Erosion = 1; }
	else if (Case == TEXT("Soaked")) { S.Rivers = 1; S.Lakes = 1; }
	else if (Case == TEXT("OneBiome")) { In.Biomes.SetNum(1); In.Plants.SetNum(3); }
	else if (Case == TEXT("Uneven")) { In.Biomes[0].Share = 8; }
	else if (Case == TEXT("ManyBiomes"))
	{
		AddBiomes(In, 6);
	}
	const FTerragenGeneratorResult Result = Make(In);
	Expect(*this, Case, Result);
	for (const FString& Line : Result.Facts) { AddInfo(Line); }
	for (const FString& Line : Result.Warnings) { AddInfo(TEXT("Warning: ") + Line); }
	if (!Result.Data)
	{
		return false;
	}
	const FTerragenPlanetData& Data = *Result.Data;
	TestTrue(TEXT("Sea covers what was asked"), FMath::Abs(Result.SeaShare - S.WaterCoverage) < 0.04f);
	if (Case == TEXT("Dry"))
	{
		TestFalse(TEXT("A dry planet has no water"), Data.Water.ContainsByPredicate([](uint16 W) { return W != FTerragenPlanetData::NoWater; }));
	}
	if (Case == TEXT("Usual") || Case == TEXT("Soaked"))
	{
		TestTrue(TEXT("Rivers formed"), Data.Rivers.Num() > 2);
		TestTrue(TEXT("Lakes formed"), Data.Lakes.Num() > 0);
	}

	// Vegetation never splits ground people could walk across: count areas with and without it
	const FTerragenGrid& G = Data.Grid;
	const auto FlagsOf = [&](int32 Cell)
	{
		int32 F, X, Y;
		G.SplitCell(Cell, F, X, Y);
		return Data.Walk[G.LeafOfCell(F, X, Y)]->Flags[((Y & 63) << 6) + (X & 63)];
	};
	const auto CountAreas = [&](uint8 Mask)
	{
		TArray<bool> Seen;
		Seen.SetNumZeroed(G.NumCells());
		TArray<int32> Stack;
		int32 Large = 0;
		for (int32 I = 0; I < G.NumCells(); ++I)
		{
			if (Seen[I] || (FlagsOf(I) & Mask))
			{
				continue;
			}
			int32 Size = 0;
			Seen[I] = true;
			Stack.Add(I);
			while (Stack.Num() > 0)
			{
				const int32 Cell = Stack.Pop(EAllowShrinking::No);
				++Size;
				int32 Near[8];
				G.GetNeighbours(Cell, Near);
				for (int32 K = 0; K < 4; ++K)
				{
					if (!Seen[Near[K]] && !(FlagsOf(Near[K]) & Mask))
					{
						Seen[Near[K]] = true;
						Stack.Add(Near[K]);
					}
				}
			}
			Large += Size >= 12;
		}
		return Large;
	};
	constexpr uint8 Ground = uint8(ETerragenWalkFlags::TooSteep) | uint8(ETerragenWalkFlags::DeepWater);
	TestTrue(TEXT("Vegetation splits no walking area"), CountAreas(Ground | uint8(ETerragenWalkFlags::BlockedByVegetation)) <= CountAreas(Ground));

	// Saving and loading gives back the same planet
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Result.Data->Serialize(Writer);
	FTerragenPlanetData Copy;
	FMemoryReader Reader(Bytes);
	Copy.Serialize(Reader);
	TestEqual(TEXT("Saved copy matches"), Copy.ComputeHash(), Data.ComputeHash());
	AddInfo(FString::Printf(TEXT("Saved size %.1f MB"), Bytes.Num() / 1048576.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenRepeatTest, "Terragen.Repeatable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTerragenRepeatTest::RunTest(const FString&)
{
	const FTerragenGeneratorInput In = TerragenDev::StandInInput(3, 110);
	const FTerragenGeneratorResult A = Make(In), B = Make(In), C = Make(TerragenDev::StandInInput(4, 110));
	Expect(*this, TEXT("First"), A);
	Expect(*this, TEXT("Second"), B);
	Expect(*this, TEXT("Other seed"), C);
	if (A.Data && B.Data && C.Data)
	{
		TestEqual(TEXT("Same seed, same planet"), A.Data->ComputeHash(), B.Data->ComputeHash());
		TestNotEqual(TEXT("Other seed, other planet"), A.Data->ComputeHash(), C.Data->ComputeHash());
		// The same on every engine version and computer
		AddInfo(FString::Printf(TEXT("Hash %016llx"), A.Data->ComputeHash()));
	}
	int32 Calls = 0;
	const FTerragenGeneratorResult Stopped = TerragenGenerator::Run(In, [&Calls](float, const TCHAR*) { return ++Calls < 4; });
	TestTrue(TEXT("Cancel stops it"), Stopped.bCancelled && !Stopped.Data);

	FTerragenGeneratorInput Bad = In;
	Bad.Biomes.Empty();
	TestTrue(TEXT("No biomes is an error"), Make(Bad).Errors.Num() > 0);
	return true;
}

/** The generator's own checks (rivers, seams, water edges, vegetation) and the biome shares, on twenty worlds with two and with four biomes. */
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTerragenManySeedsTest, "Terragen.Seeds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FTerragenManySeedsTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	// In quarters, so they can run side by side
	for (const TCHAR* Part : {TEXT("TwoBiomesA"), TEXT("TwoBiomesB"), TEXT("FourBiomesA"), TEXT("FourBiomesB")})
	{
		Names.Add(Part);
		Commands.Add(Part);
	}
}

bool FTerragenManySeedsTest::RunTest(const FString& Part)
{
	// -SeedRadius=250 tests full-size planets
	float Radius = 120;
	FParse::Value(FCommandLine::Get(), TEXT("SeedRadius="), Radius);
	float WorstShare = 0, WorstSea = 0, LeastWalkable = 1;
	int32 Rivers = 0, Lakes = 0, FewLakes = 0;
	for (int32 I = 0; I < 10; ++I)
	{
		const int32 Seed = (Part.EndsWith(TEXT("B")) ? 111 : 101) + I;
		FTerragenGeneratorInput In = TerragenDev::StandInInput(Seed, Radius);
		In.Settings.Relief = Radius * 0.12f;
		In.Settings.BiomePatchSize = Radius * 0.6f;
		AddBiomes(In, Part.StartsWith(TEXT("Four")) ? 4 : 2);
		const FTerragenGeneratorResult Result = Make(In);
		Expect(*this, FString::Printf(TEXT("Seed %d"), Seed), Result);
		for (const FString& Line : Result.Warnings) { AddInfo(FString::Printf(TEXT("Seed %d: %s"), Seed, *Line)); }
		if (!Result.Data)
		{
			continue;
		}
		for (const float Share : Result.BiomeShares)
		{
			WorstShare = FMath::Max(WorstShare, FMath::Abs(Share - 1.f / In.Biomes.Num()));
		}
		WorstSea = FMath::Max(WorstSea, FMath::Abs(Result.SeaShare - In.Settings.WaterCoverage));
		LeastWalkable = FMath::Min(LeastWalkable, Result.LargestRegionShare);
		Rivers += Result.Data->Rivers.Num();
		Lakes += Result.Data->Lakes.Num();
		FewLakes += Result.Warnings.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("lakes fit")); });
	}
	AddInfo(FString::Printf(TEXT("SEEDS radius %.0f m: biome shares off by at most %.1f points, sea by %.1f points. Largest walkable area at least %.0f%% of dry land. %.1f rivers and %.1f lakes on average."),
		Radius, WorstShare * 100, WorstSea * 100, LeastWalkable * 100, Rivers / 10.0, Lakes / 10.0));
	TestTrue(TEXT("Biome shares are within 3 points"), WorstShare <= 0.03f);
	TestTrue(TEXT("Sea is within 4 points"), WorstSea <= 0.04f);
	TestTrue(TEXT("Lakes find room on nearly every planet"), FewLakes <= 1);
	return true;
}

#endif

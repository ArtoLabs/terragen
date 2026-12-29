#include "TerragenGenerator.h"

#include "HAL/PlatformMemory.h"
#include "TerragenWork.h"

namespace
{
	/** Turns the working numbers into the compact form the game loads. */
	void PackGround(const FTerragenWork& W, FTerragenPlanetData& Out)
	{
		Out.Grid = W.Grid;
		Out.Seed = W.Set.Seed;
		float Low = MAX_flt, High = -MAX_flt;
		for (int32 V = 0; V < W.VertHeight.Num(); ++V)
		{
			Low = FMath::Min(Low, W.VertHeight[V]);
			High = FMath::Max3(High, W.VertHeight[V], W.VertWater[V]);
		}
		// Sea level must be stored exactly, so make it fall on a whole step
		const float Step = (High - Low + 0.02f) * 100 / 65000;
		const int32 Below = FMath::CeilToInt32(FMath::Max(-Low, 0.f) * 100 / Step) + 1;
		Out.HeightStep = Step;
		Out.HeightBase = -Below * Step;
		const auto Encode = [&](float Metres) { return uint16(FMath::Clamp(Below + FMath::RoundToInt32(Metres * 100 / Step), 0, 65534)); };
		Out.Heights.SetNumUninitialized(W.VertHeight.Num());
		Out.Water.SetNumUninitialized(W.VertHeight.Num());
		Out.LowestSurface = MAX_flt;
		Out.HighestGround = High * 100;
		for (int32 V = 0; V < W.VertHeight.Num(); ++V)
		{
			Out.Heights[V] = Encode(W.VertHeight[V]);
			Out.Water[V] = W.VertWater[V] == FTerragenWork::Dry ? FTerragenPlanetData::NoWater : Encode(W.VertWater[V]);
			Out.LowestSurface = FMath::Min(Out.LowestSurface, FMath::Max(W.VertHeight[V], W.VertWater[V]) * 100);
		}
	}

	void PackWater(const FTerragenWork& W, FTerragenPlanetData& Out)
	{
		for (const FTerragenWork::FRiver& River : W.Rivers)
		{
			FTerragenRiver& New = Out.Rivers.AddDefaulted_GetRef();
			New.JoinsRiver = River.Joins;
			New.EndsInLake = River.EndsInLake;
			New.LeavesLake = River.LeavesLake;
			New.Catchment = River.Catchment;
			for (const FTerragenWork::FRiverPoint& P : River.Points)
			{
				FTerragenRiverPoint& Point = New.Points.AddDefaulted_GetRef();
				Point.Position = P.Dir * ((W.RadiusM + P.Water) * 100);
				Point.Width = P.Width * 100;
				Point.Depth = P.Depth * 100;
			}
		}
		for (const FTerragenWork::FLake& Lake : W.Lakes)
		{
			FTerragenLake& New = Out.Lakes.AddDefaulted_GetRef();
			New.Altitude = Lake.Level * 100;
			New.Area = Lake.Area;
			New.Direction = Lake.Cells.Num() > 0 ? W.Dirs[Lake.Cells[Lake.Cells.Num() / 2]] : FVector3f::UpVector;
		}
	}

	void PackWalk(const FTerragenWork& W, FTerragenPlanetData& Out)
	{
		Out.CellBiome = W.Biome;
		Out.CellFlow = W.Flow;
		Out.Walk.SetNum(W.Grid.NumLeafTiles());
		ParallelFor(Out.Walk.Num(), [&](int32 Leaf)
		{
			TSharedPtr<FTerragenWalkChunk, ESPMode::ThreadSafe> Chunk = MakeShared<FTerragenWalkChunk, ESPMode::ThreadSafe>();
			const int32 Tiles = W.Grid.FaceTiles, Face = Leaf / (Tiles * Tiles), TY = Leaf / Tiles % Tiles, TX = Leaf % Tiles;
			for (int32 I = 0; I < FTerragenWalkChunk::Size; ++I)
			{
				const int32 Cell = W.Grid.CellIndex(Face, TX * 64 + (I & 63), TY * 64 + (I >> 6));
				Chunk->Flags[I] = W.WalkFlags[Cell];
				Chunk->Cost[I] = W.WalkCost[Cell];
				Chunk->Region[I] = uint16(W.Region[Cell]);
			}
			Out.Walk[Leaf] = Chunk;
		});
	}
}

FTerragenGeneratorResult TerragenGenerator::Run(const FTerragenGeneratorInput& Input, FTerragenProgress Progress)
{
	FTerragenGeneratorResult Result;
	const FTerragenPlanetSettings& S = Input.Settings;
	const auto Need = [&Result](bool bOk, const FString& Problem)
	{
		if (!bOk)
		{
			Result.Errors.Add(Problem);
		}
	};
	// The panel keeps every setting within its limits. A command line or a script does not.
	for (TFieldIterator<FNumericProperty> It(FTerragenPlanetSettings::StaticStruct()); It; ++It)
	{
		const void* Value = It->ContainerPtrToValuePtr<void>(&S);
		const float Number = It->IsInteger() ? float(It->GetSignedIntPropertyValue(Value)) : float(It->GetFloatingPointPropertyValue(Value));
		const FString Min = It->GetMetaData(TEXT("ClampMin")), Max = It->GetMetaData(TEXT("ClampMax"));
		Need(Min.IsEmpty() || (Number >= FCString::Atof(*Min) && Number <= FCString::Atof(*Max)),
			FString::Printf(TEXT("%s is %s. It must be between %s and %s."), *It->GetDisplayNameText().ToString(), *FString::SanitizeFloat(Number, 0), *Min, *Max));
	}
	Need(S.Relief <= S.Radius * 0.6f, TEXT("Relief must be no more than 60% of Radius."));
	Need(Input.Biomes.Num() > 0, TEXT("Biomes is empty. Add at least one."));
	Need(Input.Biomes.Num() <= 64, TEXT("Biomes has more than 64 entries."));
	Need(Input.Plants.Num() < MAX_uint16, TEXT("There are too many scattered meshes."));
	float Shares = 0;
	for (const FTerragenGeneratorBiome& B : Input.Biomes)
	{
		Shares += FMath::Max(B.Share, 0.f);
	}
	Need(Shares > 0 || Input.Biomes.IsEmpty(), TEXT("Biomes all have a Share of 0. Raise at least one."));
	if (Result.Errors.IsEmpty())
	{
		// Running out of memory halfway would take the whole editor down
		constexpr double BytesPerCell = 100, GB = 1024.0 * 1024 * 1024;
		const double Needed = FTerragenGrid(double(S.Radius) * 100).NumCells() * BytesPerCell / GB, Free = FPlatformMemory::GetStats().AvailablePhysical / GB;
		Need(Needed <= Free, FString::Printf(TEXT("A radius of %.0f m needs about %.1f GB of free memory, and only %.1f GB is free. Close other programs or choose a smaller Radius."), S.Radius, Needed, Free));
	}
	if (Result.Errors.Num() > 0)
	{
		return Result;
	}

	const double Began = FPlatformTime::Seconds();
	double Last = Began;
	TArray<FString> Timings;
	bool bGo = true;
	const auto Stage = [&](float Done, const TCHAR* Name, const TCHAR* Finished)
	{
		const double Now = FPlatformTime::Seconds();
		if (Finished)
		{
			Timings.Add(FString::Printf(TEXT("%s %.1f s"), Finished, Now - Last));
		}
		Last = Now;
		bGo = bGo && Progress(Done, Name);
		return bGo;
	};
	const auto Cancelled = [&]
	{
		Result.bCancelled = true;
		return Result;
	};

	if (!Stage(0, TEXT("Shaping the land"), nullptr)) { return Cancelled(); }
	FTerragenWork W(Input);
	W.MakeLand(Progress, bGo);
	if (!Stage(0.36f, TEXT("Filling lakes and tracing rivers"), TEXT("land and erosion"))) { return Cancelled(); }
	W.MakeLakesAndRivers();
	if (!Stage(0.46f, TEXT("Carving riverbeds"), TEXT("lakes and rivers"))) { return Cancelled(); }
	W.MakeVertices();
	TSharedPtr<FTerragenPlanetData, ESPMode::ThreadSafe> Data = MakeShared<FTerragenPlanetData, ESPMode::ThreadSafe>();
	PackGround(W, *Data);
	W.VertWater.Empty();
	W.MeasureCells(*Data);
	if (!Stage(0.55f, TEXT("Spreading biomes"), TEXT("riverbeds"))) { return Cancelled(); }
	W.MakeBiomes();
	if (!Stage(0.68f, TEXT("Mapping where people can walk"), TEXT("biomes"))) { return Cancelled(); }
	Result.LargestRegionShare = W.MakeWalkMap();
	if (!Stage(0.72f, TEXT("Planting"), TEXT("walking map"))) { return Cancelled(); }
	W.PlacePlants(*Data, Result.Facts);
	if (!Stage(0.84f, TEXT("Painting the ground"), TEXT("vegetation"))) { return Cancelled(); }
	W.MakeSurfaces(*Data);
	PackWater(W, *Data);
	PackWalk(W, *Data);
	if (!Stage(0.95f, TEXT("Checking the planet"), TEXT("ground surfaces"))) { return Cancelled(); }

	Validate(*Data, Input, Result);
	Stage(1, TEXT("Finished"), TEXT("checks"));
	Result.Seconds = FPlatformTime::Seconds() - Began;

	const FTerragenGrid& G = Data->Grid;
	Result.Facts.Insert(FString::Printf(TEXT("Size: %.0f m radius, %.0f m around, %d tiles, %d cells"), S.Radius, S.Radius * UE_TWO_PI, G.NumTiles(), G.NumCells()), 0);
	Result.Facts.Insert(FString::Printf(TEXT("Heights: %.1f m to %.1f m above sea level"), Data->HeightBase / 100, Data->HighestGround / 100), 1);
	Result.Facts.Insert(FString::Printf(TEXT("Water: %.0f%% sea, %d lakes, %d rivers"), Result.SeaShare * 100, Data->Lakes.Num(), Data->Rivers.Num()), 2);
	if (Data->Lakes.Num() * 2 < W.WantedLakes)
	{
		Result.Warnings.Add(FString::Printf(TEXT("Only %d of about %d lakes fit. Lakes need gentle land a little above the sea: try less Ruggedness, more Relief or another Seed."), Data->Lakes.Num(), W.WantedLakes));
	}
	Result.Facts.Insert(FString::Printf(TEXT("Walking: the largest connected area holds %.0f%% of dry land"), Result.LargestRegionShare * 100), 3);
	Result.Facts.Add(FString::Printf(TEXT("Memory: %.1f MB"), Data->GetAllocatedSize() / 1048576.0));
	Result.Facts.Add(FString::Printf(TEXT("Time: %.1f s (%s)"), Result.Seconds, *FString::Join(Timings, TEXT(", "))));
	if (Result.Errors.IsEmpty())
	{
		Result.Data = Data;
	}
	return Result;
}

void TerragenGenerator::Validate(const FTerragenPlanetData& Data, const FTerragenGeneratorInput& Input, FTerragenGeneratorResult& Result)
{
	const FTerragenGrid& G = Data.Grid;

	// Seams: every copy of a shared vertex must match
	int32 BadSeams = 0;
	for (int32 Face = 0; Face < 6; ++Face)
	{
		for (int32 I = 0; I < G.FaceVerts(); ++I)
		{
			for (const FIntPoint P : {FIntPoint(I, 0), FIntPoint(I, G.FaceCells), FIntPoint(0, I), FIntPoint(G.FaceCells, I)})
			{
				const int32 A = G.VertIndex(Face, P.X, P.Y), B = G.CanonicalVert(Face, P.X, P.Y);
				BadSeams += Data.Heights[A] != Data.Heights[B] || Data.Water[A] != Data.Water[B];
			}
		}
	}
	if (BadSeams > 0)
	{
		Result.Errors.Add(FString::Printf(TEXT("%d points along tile edges do not match, which would leave cracks."), BadSeams));
	}

	// Rivers: always down, never past a dead end
	int32 Uphill = 0, Lost = 0, Broken = 0;
	// Points are stored as floats, which on a large planet are only good to about a millimetre
	const double Rounding = 0.05 + G.Radius * 4e-7;
	for (const FTerragenRiver& R : Data.Rivers)
	{
		for (int32 K = 0; K < R.Points.Num(); ++K)
		{
			Broken += R.Points[K].Position.ContainsNaN() || !FMath::IsFinite(R.Points[K].Width);
			Uphill += K > 0 && R.Points[K].Position.Size() > R.Points[K - 1].Position.Size() + Rounding;
		}
		const FVector End(R.Points.Last().Position);
		const double Level = End.Size() - G.Radius;
		if (R.EndsInLake != INDEX_NONE)
		{
			Lost += !Data.Lakes.IsValidIndex(R.EndsInLake) || FMath::Abs(Data.Lakes[R.EndsInLake].Altitude - Level) > 1;
		}
		else if (R.JoinsRiver != INDEX_NONE)
		{
			Lost += !Data.Rivers.IsValidIndex(R.JoinsRiver) || R.JoinsRiver >= int32(&R - Data.Rivers.GetData());
		}
		else
		{
			Lost += FMath::Abs(Level) > 1;
		}
	}
	if (Uphill > 0 || Lost > 0 || Broken > 0)
	{
		Result.Errors.Add(FString::Printf(TEXT("Rivers: %d points flow uphill, %d rivers end nowhere, %d points are invalid."), Uphill, Lost, Broken));
	}

	// Water must not hang over lower ground at its edge
	int32 Leaks = 0;
	const int32 Side = G.FaceVerts();
	for (int32 V = 0; V < Data.Water.Num(); ++V)
	{
		if (Data.Water[V] != FTerragenPlanetData::NoWater && Data.Water[V] > Data.Heights[V])
		{
			const int32 Face = V / (Side * Side), X = V % Side, Y = V / Side % Side;
			for (int32 K = 0; K < 9; ++K)
			{
				Leaks += Data.Water[G.VertIndexWrapped(Face, X + K % 3 - 1, Y + K / 3 - 1)] == FTerragenPlanetData::NoWater;
			}
		}
	}
	if (Leaks > 0)
	{
		Result.Errors.Add(FString::Printf(TEXT("%d places where water would stop in mid-air."), Leaks));
	}

	// Shares
	double Sea = 0, Total = 0;
	TArray<double> Areas;
	Areas.SetNumZeroed(Input.Biomes.Num());
	for (int32 I = 0; I < G.NumCells(); ++I)
	{
		int32 F, X, Y;
		G.SplitCell(I, F, X, Y);
		const double Area = G.CellArea(X, Y);
		Total += Area;
		if (Areas.IsValidIndex(Data.CellBiome[I]))
		{
			Areas[Data.CellBiome[I]] += Area;
		}
		else
		{
			Sea += Area;
		}
	}
	Result.SeaShare = float(Sea / Total);
	double ShareSum = 0;
	for (const FTerragenGeneratorBiome& B : Input.Biomes)
	{
		ShareSum += B.Share;
	}
	for (int32 B = 0; B < Areas.Num(); ++B)
	{
		const double Got = Areas[B] / FMath::Max(Total - Sea, 1.0), Want = Input.Biomes[B].Share / ShareSum;
		Result.BiomeShares.Add(float(Got));
		Result.Facts.Add(FString::Printf(TEXT("Biome %s: %.1f%% of the land (asked for %.1f%%)"), *Input.Biomes[B].Name, Got * 100, Want * 100));
		if (FMath::Abs(Got - Want) > 0.03)
		{
			Result.Warnings.Add(FString::Printf(TEXT("%s covers %.0f%% of the land instead of %.0f%%. Try a smaller Biome Patch Size or less Climate Influence."), *Input.Biomes[B].Name, Got * 100, Want * 100));
		}
	}

	// Walking
	if (Result.LargestRegionShare < 0.6f)
	{
		Result.Warnings.Add(FString::Printf(TEXT("Only %.0f%% of dry land is connected on foot. Less Water Coverage, Ruggedness or Relief would join it up."), Result.LargestRegionShare * 100));
	}

	// Vegetation: nothing in water, nothing with a bad position
	int32 Wet = 0;
	for (int32 Leaf = 0; Leaf < G.NumLeafTiles(); ++Leaf)
	{
		for (int32 Id = Data.TileItems[Leaf]; Id < Data.TileItems[Leaf + 1]; ++Id)
		{
			const FTerragenHit Hit = Data.Sample(Data.ItemDir(Id, Leaf), false);
			Wet += Hit.bWater && Hit.WaterAltitude - Hit.Altitude > Input.Settings.MaxWadingDepth * 100;
		}
	}
	if (Wet > 0)
	{
		Result.Errors.Add(FString::Printf(TEXT("%d plants stand in deep water."), Wet));
	}
}

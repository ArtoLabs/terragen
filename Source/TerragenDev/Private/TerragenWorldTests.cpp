// Tests of planets in a running level: solid ground, cells, clearing plants, saving and streaming. No graphics needed.

#include "Misc/AutomationTest.h"
#include "TerragenDevTools.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Camera/CameraActor.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetAsset.h"
#include "Misc/App.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	/** A small planet with cube-shaped plants */
	UTerragenPlanetAsset* MakeAsset(int32 Seed, float Radius)
	{
		FTerragenGeneratorInput Input = TerragenDev::StandInInput(Seed, Radius);
		Input.Settings.Relief = Radius * 0.13f;
		Input.Settings.BiomePatchSize = Radius * 0.7f;
		const FTerragenGeneratorResult Result = TerragenGenerator::Run(Input, [](float, const TCHAR*) { return true; });
		if (!Result.Data)
		{
			return nullptr;
		}
		UTerragenPlanetAsset* Asset = NewObject<UTerragenPlanetAsset>();
		Asset->SetData(Result.Data);
		Asset->ContentHash = FString::Printf(TEXT("%016llx"), Result.Data->ComputeHash());
		for (const FTerragenGeneratorPlant& Plant : Input.Plants)
		{
			FTerragenPlantType& Type = Asset->PlantTypes.Add_GetRef(Plant.Type);
			Type.Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			Type.bCollision = Type.BlockRadius > 0;
			Type.DrawDistance = 5000;
		}
		return Asset;
	}

	struct FTestWorld
	{
		UWorld* World;

		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("TerragenTestWorld")), GetTransientPackage());
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			World->GetWorldSettings()->NotifyBeginPlay();
		}
		~FTestWorld()
		{
			// Unreal's own actors, such as the buoyancy manager, crash later if nobody tells them that play has ended
			World->BeginTearingDown();
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				It->RouteEndPlay(EEndPlayReason::Quit);
			}
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
		ATerragenPlanet* Add(UTerragenPlanetAsset* Asset, const FTransform& Where) const
		{
			ATerragenPlanet* Planet = World->SpawnActorDeferred<ATerragenPlanet>(ATerragenPlanet::StaticClass(), Where);
			Planet->Planet = Asset;
			Planet->FinishSpawning(Where);
			return Planet;
		}
		void Tick() const
		{
			World->Tick(LEVELTICK_All, 0.03f);
			++GFrameCounter;
			FPlatformProcess::Sleep(0.005f);
		}
	};

	const FTransform Askew(FRotator(31, -118, 64), FVector(123456, -65432, 7890));

	bool SameMap(const FTerragenWalkMap& A, const FTerragenWalkMap& B)
	{
		for (int32 I = 0; I < A.Chunks.Num(); ++I)
		{
			if (FMemory::Memcmp(A.Chunks[I].Get(), B.Chunks[I].Get(), sizeof(FTerragenWalkChunk)) != 0)
			{
				return false;
			}
		}
		return A.Chunks.Num() == B.Chunks.Num();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenGroundTest, "Terragen.World.SolidGround", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenGroundTest::RunTest(const FString&)
{
	const TStrongObjectPtr<UTerragenPlanetAsset> Asset(MakeAsset(3, 90));
	const FTestWorld Test;
	ATerragenPlanet* Planet = Test.Add(Asset.Get(), Askew);
	const FTerragenGrid& Grid = Asset->GetData()->Grid;
	FRandomStream Random(7);
	int32 Missed = 0, Rays = 0;
	double Worst = 0;
	for (int32 Place = 0; Place < 60; ++Place)
	{
		// Corners, edges and faces of the cube, then anywhere
		FVector Dir = Place < 27 ? FVector(Place % 3 - 1, Place / 3 % 3 - 1, Place / 9 - 1) : Random.VRand();
		if (!Dir.Normalize())
		{
			continue;
		}
		const FVector Center = Askew.TransformPosition(Dir * Grid.Radius);
		TestFalse(TEXT("Ground is not solid before it is asked for"), Place == 0 && Planet->IsReady(Center));
		Planet->LoadAreaNow(Center, 900);
		TestTrue(TEXT("Ground is ready after LoadAreaNow"), Planet->IsReady(Center, 900));
		for (int32 R = 0; R < 60; ++R)
		{
			const FVector Near = (Dir * Grid.Radius + Random.VRand() * Random.FRandRange(0, 800)).GetSafeNormal();
			const FVector From = Askew.TransformPosition(Near * (Grid.Radius + 5000)), To = Askew.TransformPosition(Near * (Grid.Radius - 5000));
			FHitResult Hit;
			++Rays;
			if (!Test.World->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility))
			{
				++Missed;
				continue;
			}
			const FTerragenSurfaceSample Sample = Planet->SampleSurface(From);
			Worst = FMath::Max(Worst, FVector::Dist(Hit.ImpactPoint, Sample.Position));
			if (R == 0)
			{
				TestTrue(TEXT("Normals point away from the planet"), (Hit.ImpactNormal | Planet->GetUpVector(From)) > 0.3);
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d rays, %d missed, farthest from the sampled ground: %.3f cm"), Rays, Missed, Worst));
	TestEqual(TEXT("Every ray hits the ground"), Missed, 0);
	TestTrue(TEXT("Sampled and solid ground agree within 0.5 cm"), Worst < 0.5);

	// Other plugins ask about the land a lot, so it has to answer quickly
	TArray<FVector> Places;
	for (int32 I = 0; I < 50000; ++I)
	{
		Places.Add(Askew.TransformPosition(Random.VRand() * Grid.Radius));
	}
	double Sum = 0;
	const double Start = FPlatformTime::Seconds();
	for (const FVector& Place : Places)
	{
		Sum += Planet->SampleSurface(Place).Position.X;
	}
	const double Micro = (FPlatformTime::Seconds() - Start) * 1e6 / Places.Num();
	AddInfo(FString::Printf(TEXT("SampleSurface takes %.2f microseconds (%.0f)"), Micro, Sum));
	TestTrue(TEXT("SampleSurface takes under 5 microseconds"), Micro < 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenCellsTest, "Terragen.World.Cells", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenCellsTest::RunTest(const FString&)
{
	const TStrongObjectPtr<UTerragenPlanetAsset> Asset(MakeAsset(4, 60)), Other(MakeAsset(5, 50));
	const FTestWorld Test;
	const ATerragenPlanet* Planet = Test.Add(Asset.Get(), Askew);
	const ATerragenPlanet* Second = Test.Add(Other.Get(), FTransform(Askew.GetLocation() + FVector(0, 20000, 0)));
	const FTerragenGrid& Grid = Asset->GetData()->Grid;
	FRandomStream Random(8);
	int32 Lost = 0, OneWay = 0, Wrong = 0;
	for (int32 K = 0; K < 3000; ++K)
	{
		const int32 Cell = K < 1500 ? Random.RandHelper(6) * Grid.FaceCells * Grid.FaceCells + (K % 2 ? K % Grid.FaceCells : (K % Grid.FaceCells) * Grid.FaceCells) : Random.RandHelper(Grid.NumCells());
		const FTerragenCellId Id = Grid.ToId(Cell);
		Lost += Planet->CellAt(Planet->CellCenter(Id)) != Id;
		for (const FTerragenCellId Near : Planet->GetNeighbours(Id))
		{
			OneWay += !Planet->GetNeighbours(Near).Contains(Id);
			Wrong += FVector::Dist(Planet->CellCenter(Near), Planet->CellCenter(Id)) > 400;
		}
		bool bWalkable;
		int32 Flags, Cost, Region;
		Wrong += !Planet->GetCell(Id, bWalkable, Flags, Cost, Region) || bWalkable != Planet->SampleSurface(Planet->CellCenter(Id)).bWalkable;
	}
	TestEqual(TEXT("Cells found again from their centres"), Lost, 0);
	TestEqual(TEXT("Neighbours that do not agree"), OneWay, 0);
	TestEqual(TEXT("Cells with wrong answers"), Wrong, 0);
	TestFalse(TEXT("Another planet's cell is refused"), Asset->GetData()->Grid.LeafLevel != Other->GetData()->Grid.LeafLevel && Second->CellCenter(Grid.ToId(0)) != Second->GetActorLocation());

	const FVector Anywhere = Planet->CellCenter(Grid.ToId(1234));
	const FTransform Frame = Planet->MakeLocalFrame(Anywhere, FVector(0.3, 0.2, 0.9));
	TestTrue(TEXT("Local frames stand upright"), Frame.GetUnitAxis(EAxis::Z).Equals(Planet->GetUpVector(Anywhere), 1e-6));
	TestTrue(TEXT("Local frames stand on the ground"), Frame.GetLocation().Equals(Anywhere, 0.01));
	TestTrue(TEXT("Finds the nearest planet"), UTerragenSubsystem::FindPlanetAt(Test.World, Anywhere) == Planet);
	TestTrue(TEXT("Finds the second planet"), UTerragenSubsystem::FindPlanetAt(Test.World, Second->GetActorLocation() + FVector(0, 6000, 0)) == Second);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenClearingTest, "Terragen.World.Clearing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenClearingTest::RunTest(const FString&)
{
	const TStrongObjectPtr<UTerragenPlanetAsset> Asset(MakeAsset(6, 80)), Other(MakeAsset(7, 80));
	const FTestWorld Test;
	ATerragenPlanet* Planet = Test.Add(Asset.Get(), Askew);
	const FTerragenPlanetData& Data = *Asset->GetData();
	const TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> Before = Planet->AcquireWalkMap();
	TArray<FTerragenWalkChunk> Copy;
	for (const auto& Chunk : Before->Chunks)
	{
		Copy.Add(*Chunk);
	}

	// Building sites around some trees
	FRandomStream Random(9);
	TArray<FTerragenFootprint> Sites;
	int32 Removed = 0;
	for (int32 I = 0; I < 12; ++I)
	{
		const int32 Item = Random.RandHelper(Data.Items.Num());
		FTerragenFootprint& Site = Sites.AddDefaulted_GetRef();
		Site.Center = Askew.TransformPosition(Data.ItemDir(Item, Data.TileOfItem(Item)) * Data.Grid.Radius);
		Site.Heading = Random.VRand();
		Site.Size = FVector2D(Random.FRandRange(300, 1600), Random.FRandRange(300, 1200));
		TArray<int32> Expected = Planet->SampleFootprint(Site).Vegetation;
		TArray<int32> Got = Planet->ClearVegetation(Site);
		Expected.Sort();
		Got.Sort();
		TestTrue(TEXT("Clears exactly what the site report listed"), Expected == Got);
		TestEqual(TEXT("Nothing is left on the site"), Planet->SampleFootprint(Site).Vegetation.Num(), 0);
		Removed += Got.Num();

		// Every cell on the site is free of plants
		const FTransform Frame = Planet->MakeLocalFrame(Site.Center, Site.Heading);
		for (double X = -0.5; X <= 0.5; X += 0.1)
		{
			for (double Y = -0.5; Y <= 0.5; Y += 0.1)
			{
				const FTerragenSurfaceSample Sample = Planet->SampleSurface(Frame.TransformPosition(FVector(X * Site.Size.X, Y * Site.Size.Y, 0)));
				if (Sample.WalkFlags & int32(ETerragenWalkFlags::BlockedByVegetation))
				{
					const FVector Local = Frame.InverseTransformPosition(Planet->CellCenter(Sample.Cell));
					TestFalse(TEXT("A cleared cell is still blocked"), FMath::Abs(Local.X) < Site.Size.X / 2 - 1 && FMath::Abs(Local.Y) < Site.Size.Y / 2 - 1);
				}
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d plants cleared from %d sites"), Removed, Sites.Num()));
	TestTrue(TEXT("Something was cleared"), Removed > 12);
	const TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> After = Planet->AcquireWalkMap();
	TestTrue(TEXT("Clearing makes a new map"), After->Version > Before->Version && !SameMap(*Before, *After));
	for (int32 I = 0; I < Copy.Num(); ++I)
	{
		if (FMemory::Memcmp(&Copy[I], Before->Chunks[I].Get(), sizeof(FTerragenWalkChunk)) != 0)
		{
			AddError(TEXT("A map someone was still reading has changed"));
			break;
		}
	}

	// Save, and load into a fresh copy of the same planet
	const TArray<uint8> State = Planet->GetVegetationState();
	AddInfo(FString::Printf(TEXT("Saved state: %d bytes"), State.Num()));
	ATerragenPlanet* Loaded = Test.Add(Asset.Get(), FTransform(FVector(0, 0, 900000)));
	TestTrue(TEXT("State loads into the same planet"), Loaded->SetVegetationState(State));
	TestTrue(TEXT("The loaded map matches"), SameMap(*Loaded->AcquireWalkMap(), *After));
	TestTrue(TEXT("Saving again gives the same state"), Loaded->GetVegetationState() == State);
	TestFalse(TEXT("Another planet refuses the state"), Test.Add(Other.Get(), FTransform(FVector(0, 0, -900000)))->SetVegetationState(State));
	TestFalse(TEXT("Damaged state is refused"), Loaded->SetVegetationState(TArray<uint8>(State.GetData(), State.Num() / 2)));
	TestTrue(TEXT("A refused state changes nothing"), SameMap(*Loaded->AcquireWalkMap(), *After));

	// Fell one tree and put it back
	const TArray<int32> One = {Random.RandHelper(Data.Items.Num())};
	Loaded->SetVegetationState(Test.Add(Asset.Get(), FTransform(FVector(0, 900000, 0)))->GetVegetationState());
	TestTrue(TEXT("Loading an untouched state restores everything"), SameMap(*Loaded->AcquireWalkMap(), *Before));
	Loaded->RemoveVegetation(One);
	FTransform Where;
	UStaticMesh* Mesh = nullptr;
	ETerragenLayer Layer;
	bool bRemoved = false;
	TestTrue(TEXT("An item can be looked up"), Loaded->GetVegetationItem(One[0], Where, Mesh, Layer, bRemoved) && bRemoved && Mesh);
	Loaded->RestoreVegetation(One);
	TestTrue(TEXT("One tree felled and restored"), SameMap(*Loaded->AcquireWalkMap(), *Before));

	for (const FTerragenFootprint& Site : Sites)
	{
		Planet->RestoreArea(Site);
	}
	TestTrue(TEXT("Restoring every site gives back the original map"), SameMap(*Planet->AcquireWalkMap(), *Before));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenHorizonTest, "Terragen.World.Horizon", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenHorizonTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: land is only shown with graphics"));
		return true;
	}
	// Run over a small planet. New land keeps coming over the horizon, and the land that is already there must not change for it.
	const TStrongObjectPtr<UTerragenPlanetAsset> Asset(MakeAsset(5, 130));
	const FTestWorld Test;
	const ATerragenPlanet* Planet = Test.Add(Asset.Get(), Askew);
	ACameraActor* Camera = Test.World->SpawnActor<ACameraActor>();
	APlayerController* Player = Test.World->SpawnActor<APlayerController>();
	Player->SetAsLocalPlayerController();
	Player->SetViewTarget(Camera);
	const auto Look = [&](double Metres)
	{
		const FVector Up = FVector(0.2, 0.1, 1).GetSafeNormal().RotateAngleAxisRad(Metres * 100 / Asset->GetData()->Grid.Radius, FVector(1, -2, 0).GetSafeNormal());
		const FTerragenSurfaceSample Ground = Planet->SampleSurface(Askew.TransformPosition(Up * Asset->GetData()->Grid.Radius));
		Camera->SetActorLocation(Ground.Position + Ground.Up * (Ground.WaterDepth + 165));
		Test.Tick();
		int32 Tiles = 0;
		Planet->ForEachComponent<UPrimitiveComponent>(false, [&Tiles](const UPrimitiveComponent* C) { Tiles += C->IsVisible() && C->GetClass()->GetName() == TEXT("TerragenTileComponent"); });
		return Tiles;
	};
	int32 Before = 0;
	for (int32 I = 0; I < 200; ++I)
	{
		Before = Look(0);
	}
	int32 Fewest = Before, Drops = 0;
	for (int32 I = 0; I < 900; ++I)
	{
		// 9 m/s
		const int32 Now = Look(I * 0.27);
		Fewest = FMath::Min(Fewest, Now);
		Drops += Now < Before / 2;
		Before = FMath::Max(Now, 1);
	}
	AddInfo(FString::Printf(TEXT("Never fewer than %d tiles, %s"), Fewest, *Planet->GetStatusText()));
	TestTrue(TEXT("There is land"), Fewest > 0);
	TestEqual(TEXT("Times the land around the player was swapped for coarse land"), Drops, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenStreamingTest, "Terragen.World.Streaming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenStreamingTest::RunTest(const FString&)
{
	const TStrongObjectPtr<UTerragenPlanetAsset> Asset(MakeAsset(8, 120));
	const FTestWorld Test;
	ATerragenPlanet* Planet = Test.Add(Asset.Get(), Askew);
	const FTerragenPlanetData& Data = *Asset->GetData();

	// Stand next to a tree
	int32 Tree = 0;
	while (Asset->PlantTypes[Data.Items[Tree].Type].Layer != ETerragenLayer::Tall)
	{
		++Tree;
	}
	FTransform Where;
	UStaticMesh* Mesh = nullptr;
	ETerragenLayer Layer;
	bool bRemoved = true;
	Planet->GetVegetationItem(Tree, Where, Mesh, Layer, bRemoved);
	const FVector Up = Planet->GetUpVector(Where.GetLocation());
	AActor* Person = Test.World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Person);
	Person->SetRootComponent(Root);
	Root->RegisterComponent();
	Person->SetActorLocation(Where.GetLocation() + Up * 100);
	TestFalse(TEXT("Not ready at first"), Planet->IsReady(Person->GetActorLocation()));
	Planet->AddStreamingSource(Person, 2500);
	const double Start = FPlatformTime::Seconds();
	while (!Planet->IsReady(Person->GetActorLocation(), 2500) && FPlatformTime::Seconds() - Start < 10)
	{
		Test.Tick();
	}
	AddInfo(FString::Printf(TEXT("Ground ready after %.2f s. %s"), FPlatformTime::Seconds() - Start, *Planet->GetStatusText()));
	TestTrue(TEXT("Ground streams in around a source"), Planet->IsReady(Person->GetActorLocation(), 2500));

	// Trees become solid too, and a trace that hits one says which it is
	FHitResult Hit;
	bool bFound = false;
	while (!bFound && FPlatformTime::Seconds() - Start < 15)
	{
		Test.Tick();
		const FVector Side = Where.GetUnitAxis(EAxis::X);
		bFound = Test.World->LineTraceSingleByChannel(Hit, Where.GetLocation() + Up * 30 + Side * 300, Where.GetLocation() + Up * 30, ECC_Visibility) && Planet->VegetationFromHit(Hit.GetComponent(), Hit.Item) == Tree;
	}
	TestTrue(TEXT("A trace finds the tree and its ID"), bFound);
	Planet->RemoveVegetation({Tree});
	Test.Tick();
	Test.World->LineTraceSingleByChannel(Hit, Where.GetLocation() + Up * 30 + Where.GetUnitAxis(EAxis::X) * 300, Where.GetLocation() + Up * 30, ECC_Visibility);
	TestTrue(TEXT("A felled tree is no longer solid"), Planet->VegetationFromHit(Hit.GetComponent(), Hit.Item) != Tree);

	Planet->RemoveStreamingSource(Person);
	const double Left = FPlatformTime::Seconds();
	while (Planet->IsReady(Person->GetActorLocation()) && FPlatformTime::Seconds() - Left < 12)
	{
		Test.Tick();
	}
	TestFalse(TEXT("Ground is dropped once nobody needs it"), Planet->IsReady(Person->GetActorLocation()));
	return true;
}

#endif

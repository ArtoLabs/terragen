#include "TerragenTrials.h"

#include "Algo/Accumulate.h"
#include "Async/ParallelFor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "TerragenPlanet.h"
#include "TerragenWalker.h"

bool UTerragenTrials::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->WorldType == EWorldType::Game && FString(FCommandLine::Get()).Contains(TEXT("-TerragenTrial="));
}

void UTerragenTrials::Finish(bool bPassed)
{
	const double Real = FPlatformTime::Seconds() - Began;
	UE_LOG(LogTerragen, Display, TEXT("TRIAL %s %s. %.0f s of game time in %.0f s, %.2f ms per frame"), *Trial, bPassed ? TEXT("PASSED") : TEXT("FAILED"), Time, Real, Real * 1000 / FMath::Max(Frames, 1));
	Trial.Reset();
	FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
}

ATerragenWalker* UTerragenTrials::SpawnWalker(ATerragenPlanet& Planet, const FVector& Dir, float Speed)
{
	const FTerragenPlanetData& Data = *Planet.GetData();
	const FTransform T = Planet.GetActorTransform();
	const FVector Place = T.TransformPosition(Dir * (Data.Grid.Radius + Data.Sample(Dir, false).Altitude + 100));
	ATerragenWalker* Walker = GetWorld()->SpawnActor<ATerragenWalker>(Place, FRotationMatrix::MakeFromZ(T.TransformVector(Dir)).Rotator());
	Walker->GetCharacterMovement()->MaxWalkSpeed = Speed;
	Walker->GetCharacterMovement()->bRunPhysicsWithNoController = true;
	Planet.AddStreamingSource(Walker, 1500);
	return Walker;
}

void UTerragenTrials::Tick(float DeltaSeconds)
{
	ATerragenPlanet* Planet = nullptr;
	for (TActorIterator<ATerragenPlanet> It(GetWorld()); It && !Planet; ++It)
	{
		Planet = *It;
	}
	if (!Planet || !Planet->HasPlanet() || !GetWorld()->HasBegunPlay())
	{
		return;
	}
	if (Frames++ == 0)
	{
		FParse::Value(FCommandLine::Get(), TEXT("-TerragenTrial="), Trial);
		Began = FPlatformTime::Seconds();
		if (Trial == TEXT("Round"))
		{
			StartRound(*Planet);
		}
		else if (Trial == TEXT("Crowd"))
		{
			StartCrowd(*Planet);
		}
		return;
	}
	Time += DeltaSeconds;
	if (Trial == TEXT("Round"))
	{
		TickRound(*Planet);
	}
	else if (Trial == TEXT("Crowd"))
	{
		TickCrowd(*Planet, DeltaSeconds);
	}
}

// ---------------------------------------------------------------- Right around the planet

void UTerragenTrials::StartRound(ATerragenPlanet& Planet)
{
	int32 Count = 8;
	FParse::Value(FCommandLine::Get(), TEXT("-Walkers="), Count);
	const TPair<const TCHAR*, FVector> Special[] = {
		{TEXT("Equator"), FVector(0, 0, 1)},
		{TEXT("Over both poles"), FVector(1, 0, 0)},
		{TEXT("Through four cube corners"), FVector(1, -1, 0)},
		{TEXT("Along cube edges"), FVector(1, 0, 1)},
		{TEXT("Hexagon through six faces"), FVector(1, 1, 1)}};
	for (int32 I = 0; I < Count; ++I)
	{
		FRoundWalker& W = Walkers.AddDefaulted_GetRef();
		W.Name = I < UE_ARRAY_COUNT(Special) ? Special[I].Key : *FString::Printf(TEXT("Tilted circle %d"), I);
		W.Pole = (I < UE_ARRAY_COUNT(Special) ? Special[I].Value : Random.VRand()).GetSafeNormal();
		FVector Other;
		W.Pole.FindBestAxisVectors(W.Start, Other);
		W.Last = W.Start;
		W.Body = SpawnWalker(Planet, W.Start, 600);
	}
}

void UTerragenTrials::TickRound(ATerragenPlanet& Planet)
{
	const double Radius = Planet.GetSeaLevelRadius();
	bool bAllDone = true;
	for (FRoundWalker& W : Walkers)
	{
		ATerragenWalker* Body = W.Body.Get();
		if (!Body || W.Finished > 0)
		{
			continue;
		}
		const FVector Dir = Planet.GetActorQuat().UnrotateVector(Body->GetActorLocation() - Planet.GetActorLocation()).GetSafeNormal();
		W.Turned += FMath::Asin(FMath::Clamp((W.Last ^ Dir) | W.Pole, -1.0, 1.0));
		W.Last = Dir;
		// Straight ahead, leaning back towards the circle if pushed off it
		Body->Wish = Planet.GetActorQuat().RotateVector(((W.Pole ^ Dir).GetSafeNormal() - W.Pole * FMath::Clamp((Dir | W.Pole) * Radius / 200, -0.7, 0.7)).GetSafeNormal());
		if (W.Turned * Radius > W.Marked + 100)
		{
			W.Marked = W.Turned * Radius;
			W.MarkedAt = Time;
		}
		else if (Time - W.MarkedAt > 3 + Body->Waited)
		{
			++W.Snags;
			W.MarkedAt = Time;
			UE_LOG(LogTerragen, Warning, TEXT("TRIAL %s is held up at %s after %.0f m"), *W.Name, *Dir.ToCompactString(), W.Turned * Radius / 100);
		}
		if (W.Turned >= UE_DOUBLE_TWO_PI)
		{
			W.Finished = Time;
			UE_LOG(LogTerragen, Display, TEXT("TRIAL %-26s back at the start after %.0f m and %.0f s. Missed it by %.2f m. Held up %d times, waited %.1f s for ground, sank at most %.1f cm"),
				*W.Name, W.Turned * Radius / 100, Time, FVector::Dist(Dir, W.Start) * Radius / 100, W.Snags, Body->Waited, Body->Sunk);
			Body->Wish = FVector::ZeroVector;
		}
		bAllDone &= W.Finished > 0;
	}
	if (bAllDone || Time > 900)
	{
		bool bGood = bAllDone;
		for (const FRoundWalker& W : Walkers)
		{
			bGood &= W.Snags == 0 && W.Body.IsValid() && W.Body->Sunk < 20;
			if (W.Finished == 0)
			{
				UE_LOG(LogTerragen, Error, TEXT("TRIAL %s never got back: %.0f m"), *W.Name, W.Turned * Radius / 100);
			}
		}
		Finish(bGood);
	}
}

// ---------------------------------------------------------------- A crowd with blocks dropped in its way

void UTerragenTrials::StartCrowd(ATerragenPlanet& Planet)
{
	int32 Npcs = 50, Agents = 450;
	FParse::Value(FCommandLine::Get(), TEXT("-Npcs="), Npcs);
	FParse::Value(FCommandLine::Get(), TEXT("-Agents="), Agents);
	FParse::Value(FCommandLine::Get(), TEXT("-Journey="), Journey);
	const TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> Map = Planet.AcquireWalkMap();
	People.SetNum(Npcs + Agents);
	for (int32 I = 0; I < People.Num(); ++I)
	{
		FPerson& P = People[I];
		int32 Cell;
		do
		{
			Cell = Random.RandHelper(Map->Grid.NumCells());
		}
		while (!Map->IsWalkable(Cell) || Map->Get(Cell).Region != 1);
		P.Dir = Map->Grid.CellDir(Cell);
		P.Speed = Random.FRandRange(140, 320);
		if (I < Npcs)
		{
			P.Body = SpawnWalker(Planet, P.Dir, P.Speed);
		}
	}
}

void UTerragenTrials::ChooseGoal(ATerragenPlanet& Planet, FPerson& Person)
{
	const TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> Map = Planet.AcquireWalkMap();
	const FTerragenGrid& Grid = Map->Grid;
	const int32 Here = Grid.CellAtDir(Person.Dir);
	const uint16 Region = Map->Get(Here).Region;
	// Mostly errands nearby, sometimes a journey. On a small planet that can lead anywhere
	const bool bFar = Random.FRand() < 0.25f;
	for (int32 Try = 0; Try < 200; ++Try)
	{
		const FVector Way = Random.VRand();
		FVector Dir = Way;
		if (!bFar)
		{
			Dir = (Person.Dir * Grid.Radius + Way * Random.FRandRange(2000, 15000)).GetSafeNormal();
		}
		else if (Journey * 100 < UE_DOUBLE_PI * Grid.Radius)
		{
			const double Angle = Journey * 100 * FMath::Sqrt(Random.FRand()) / Grid.Radius;
			Dir = Person.Dir * FMath::Cos(Angle) + FVector::VectorPlaneProject(Way, Person.Dir).GetSafeNormal() * FMath::Sin(Angle);
		}
		const int32 Cell = Grid.CellAtDir(Dir);
		if (Cell != Here && FTerragenPathfinder::CanStand(*Map, *Blocked, Cell) && Map->Get(Cell).Region == Region)
		{
			Person.Goal = Cell;
			Seek(Planet, Person);
			return;
		}
	}
	Person.RestUntil = Time + 5;
}

void UTerragenTrials::Seek(ATerragenPlanet& Planet, FPerson& Person)
{
	const TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> Map = Planet.AcquireWalkMap();
	int32 From = Map->Grid.CellAtDir(Person.Dir);
	if (!FTerragenPathfinder::CanStand(*Map, *Blocked, From))
	{
		// Brushing past something: start from the nearest free cell
		TArray<int32> Near;
		Map->Grid.CellsInDisc(Person.Dir, 260, Near);
		double Best = MAX_dbl;
		int32 Free = From;
		for (const int32 Cell : Near)
		{
			const double Distance = FVector::DistSquared(Map->Grid.CellDir(Cell), Person.Dir);
			if (Distance < Best && FTerragenPathfinder::CanStand(*Map, *Blocked, Cell))
			{
				Best = Distance;
				Free = Cell;
			}
		}
		From = Free;
	}
	Person.Path.Reset();
	Person.Next = 0;
	Person.SearchedBlocks = BlockVersion;
	Person.SearchBegan = Time;
	Person.Search = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Map, Blocked = Blocked, From, To = Person.Goal] { return FTerragenPathfinder::Find(*Map, *Blocked, From, To); }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

void UTerragenTrials::DropBlock(ATerragenPlanet& Planet)
{
	const FTerragenPlanetData& Data = *Planet.GetData();
	for (int32 Try = 0; Try < 30; ++Try)
	{
		const FPerson& Victim = People[Random.RandHelper(People.Num())];
		if (Victim.Path.Num() - Victim.Next < 40)
		{
			continue;
		}
		const FVector Dir = Data.Grid.CellDir(Victim.Path[Victim.Next + Random.RandRange(12, 25)]);
		if (People.ContainsByPredicate([&](const FPerson& P) { return FVector::Dist(P.Dir, Dir) * Data.Grid.Radius < 400; }))
		{
			continue;
		}
		FBlock& Block = Blocks.AddDefaulted_GetRef();
		Data.Grid.CellsInDisc(Dir, 212 + 34, Block.Cells);
		Block.Until = Time + 120;
		const FTransform Frame = Planet.MakeLocalFrame(Planet.GetActorTransform().TransformPosition(Dir * Data.Grid.Radius), Random.VRand());
		AStaticMeshActor* Actor = GetWorld()->SpawnActorDeferred<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Frame.GetRotation(), Frame.GetLocation() + Frame.GetUnitAxis(EAxis::Z) * 50));
		Actor->SetMobility(EComponentMobility::Movable);
		Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		Actor->FinishSpawning(FTransform(Frame.GetRotation(), Frame.GetLocation() + Frame.GetUnitAxis(EAxis::Z) * 50));
		Actor->SetActorScale3D(FVector(3));
		Block.Actor = Actor;
		TSharedRef<FBlocked, ESPMode::ThreadSafe> Now = MakeShared<FBlocked, ESPMode::ThreadSafe>(*Blocked);
		Now->Append(Block.Cells);
		Blocked = Now;
		++BlockVersion;
		++BlocksDropped;

		// Only people whose way is blocked look for a new one
		const TSet<int32> New(Block.Cells);
		for (FPerson& P : People)
		{
			for (int32 K = P.Next; K < P.Path.Num(); ++K)
			{
				if (New.Contains(P.Path[K]))
				{
					++Rerouted;
					if (New.Contains(P.Goal))
					{
						P.Path.Reset();
						ChooseGoal(Planet, P);
					}
					else
					{
						Seek(Planet, P);
					}
					break;
				}
			}
		}
		return;
	}
}

void UTerragenTrials::LiftBlocks()
{
	const int32 Before = Blocks.Num();
	Blocks.RemoveAll([this](const FBlock& B)
	{
		if (B.Until < Time)
		{
			if (B.Actor.IsValid())
			{
				B.Actor->Destroy();
			}
			return true;
		}
		return false;
	});
	if (Blocks.Num() != Before)
	{
		TSharedRef<FBlocked, ESPMode::ThreadSafe> Now = MakeShared<FBlocked, ESPMode::ThreadSafe>();
		for (const FBlock& B : Blocks)
		{
			Now->Append(B.Cells);
		}
		Blocked = Now;
	}
}

void UTerragenTrials::TickCrowd(ATerragenPlanet& Planet, float DeltaSeconds)
{
	const FTerragenPlanetData& Data = *Planet.GetData();
	const FTerragenGrid& Grid = Data.Grid;
	const FTransform T = Planet.GetActorTransform();
	const TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> Map = Planet.AcquireWalkMap();
	const double Start = FPlatformTime::Seconds();

	if (Start > NextNews)
	{
		NextNews = Start + 10;
		int32 Searching = 0;
		for (const FPerson& P : People)
		{
			Searching += P.Search.IsValid();
		}
		UE_LOG(LogTerragen, Display, TEXT("TRIAL %.0f s: %d searches done taking %.1f s, %d running, %d blocks, %d rerouted, stuck %d times"), Time, SearchTimes.Num(), Algo::Accumulate(SearchTimes, 0.f) / 1000, Searching, Blocks.Num(), Rerouted, Stuck);
	}
	LiftBlocks();
	if (Time > NextBlock)
	{
		NextBlock = Time + 6;
		DropBlock(Planet);
	}

	for (FPerson& P : People)
	{
		ATerragenWalker* Body = P.Body.Get();
		if (Body)
		{
			P.Dir = T.InverseTransformPosition(Body->GetActorLocation()).GetSafeNormal();
			Body->Wish = FVector::ZeroVector;
			WorstSunk = FMath::Max(WorstSunk, Body->Sunk);
		}
		if (P.Search.IsValid())
		{
			if (!P.Search.IsCompleted())
			{
				// The trial runs faster than real time, so do not let a search fall further behind than it would in the game
				if (Time - P.SearchBegan < 0.25)
				{
					continue;
				}
				P.Search.Wait();
			}
			FResult Result = MoveTemp(P.Search.GetResult());
			P.Search = {};
			if (!Result.bFound)
			{
				++NoWay;
				P.RestUntil = Time + 1;
				P.Goal = INDEX_NONE;
				const FTerragenWalkCell From = Map->Get(Grid.CellAtDir(P.Dir));
				UE_LOG(LogTerragen, Warning, TEXT("TRIAL no way for person %d from %s (flags %d, region %d)"), int32(&P - People.GetData()), *P.Dir.ToCompactString(), From.Flags, From.Region);
				continue;
			}
			SearchTimes.Add(float(Result.Milliseconds));
			SearchLengths.Add(Result.Length);
			P.Path = MoveTemp(Result.Cells);
			P.Next = 0;
			P.Mark = P.Dir;
			P.MarkedAt = Time;
			// A block may have landed while the search was running
			if (P.SearchedBlocks != BlockVersion && P.Path.ContainsByPredicate([this](int32 Cell) { return Blocked->Contains(Cell); }))
			{
				++Rerouted;
				Blocked->Contains(P.Goal) ? ChooseGoal(Planet, P) : Seek(Planet, P);
				continue;
			}
		}
		if (P.Path.IsEmpty())
		{
			if (Time > P.RestUntil)
			{
				ChooseGoal(Planet, P);
			}
			continue;
		}
		if (FVector::Dist(P.Dir, Grid.CellDir(P.Goal)) * Grid.Radius < 70)
		{
			++P.Trips;
			P.Path.Reset();
			P.RestUntil = Time + Random.FRandRange(0, 3);
			continue;
		}
		if (Body)
		{
			// Aim for the farthest cell within five metres that can be reached in a straight line
			while (P.Next < P.Path.Num() - 1 && FVector::Dist(P.Dir, Grid.CellDir(P.Path[P.Next])) * Grid.Radius < 60)
			{
				++P.Next;
			}
			int32 Aim = P.Next;
			for (int32 K = FMath::Min(P.Next + 8, P.Path.Num() - 1); K > P.Next; --K)
			{
				if (FVector::Dist(P.Dir, Grid.CellDir(P.Path[K])) * Grid.Radius < 500 && FTerragenPathfinder::IsStraightClear(*Map, *Blocked, P.Dir, Grid.CellDir(P.Path[K])))
				{
					Aim = P.Next = K;
					break;
				}
			}
			Body->Wish = T.TransformVector(FVector::VectorPlaneProject(Grid.CellDir(P.Path[Aim]) - P.Dir, P.Dir).GetSafeNormal());
			const double Moved = FVector::Dist(P.Dir, P.Mark) * Grid.Radius;
			if (Moved > 100)
			{
				P.Walked += Moved / 100;
				P.Mark = P.Dir;
				P.MarkedAt = Time;
			}
			else if (Time - P.MarkedAt > 6)
			{
				++Stuck;
				const FTerragenHit Hit = Data.Sample(P.Dir);
				const FTerragenWalkCell Cell = Map->Get(Grid.CellAtDir(P.Dir));
				UE_LOG(LogTerragen, Warning, TEXT("TRIAL person %d is stuck at %s: flags %d, slope %.0f, water %d, speed %.0f, aiming %.1f m away, waited %.1f s"), int32(&P - People.GetData()), *P.Dir.ToCompactString(), Cell.Flags,
					FMath::RadiansToDegrees(FMath::Acos(Hit.Normal | P.Dir)), Hit.bWater, Body->GetVelocity().Size(), FVector::Dist(P.Dir, Grid.CellDir(P.Path[Aim])) * Grid.Radius / 100, Body->Waited);
				P.MarkedAt = Time;
				Seek(Planet, P);
			}
			else if (FVector::Dist(P.Dir, Grid.CellDir(P.Path[Aim])) * Grid.Radius > 1000)
			{
				UE_LOG(LogTerragen, Display, TEXT("TRIAL person %d lost their way: at %s, path from %s, aim %d of %d is %.1f m away, moved %.1f m, speed %.0f, height %.1f m"), int32(&P - People.GetData()), *P.Dir.ToCompactString(), *Grid.CellDir(P.Path[0]).ToCompactString(), Aim, P.Path.Num(),
					FVector::Dist(P.Dir, Grid.CellDir(P.Path[Aim])) * Grid.Radius / 100, Moved / 100, Body->GetVelocity().Size(), (T.InverseTransformPosition(Body->GetActorLocation()).Size() - Grid.Radius) / 100);
				Seek(Planet, P);
			}
		}
	}
	FollowSeconds += FPlatformTime::Seconds() - Start;

	// People without bodies slide along their paths, standing on the sampled ground
	const double AgentStart = FPlatformTime::Seconds();
	TArray<FVector> Feet;
	Feet.SetNumUninitialized(People.Num());
	ParallelFor(People.Num(), [&](int32 I)
	{
		FPerson& P = People[I];
		if (P.Body.IsValid() || P.Path.IsEmpty())
		{
			return;
		}
		double Left = P.Speed * DeltaSeconds / Grid.Radius;
		while (Left > 0 && P.Next < P.Path.Num())
		{
			const FVector Target = Grid.CellDir(P.Path[P.Next]);
			const double Distance = FVector::Dist(P.Dir, Target);
			if (Distance > Left)
			{
				P.Dir = (P.Dir + (Target - P.Dir) * (Left / Distance)).GetSafeNormal();
				Left = 0;
			}
			else
			{
				P.Dir = Target;
				Left -= Distance;
				++P.Next;
			}
		}
		P.Walked += (P.Speed * DeltaSeconds - Left * Grid.Radius) / 100;
		Feet[I] = P.Dir * (Grid.Radius + Data.Sample(P.Dir, false).Altitude);
	}, People.Num() < 100);
	AgentSeconds += FPlatformTime::Seconds() - AgentStart;

	// Nobody may be where they cannot stand
	for (const FPerson& P : People)
	{
		if (!P.Body.IsValid() && P.Path.Num() > 0)
		{
			const int32 Cell = Grid.CellAtDir(P.Dir);
			InsideBlock += Blocked->Contains(Cell);
			Trespasses += !Map->IsWalkable(Cell);
		}
	}

	float Minutes = 10;
	FParse::Value(FCommandLine::Get(), TEXT("-Minutes="), Minutes);
	if (Time < Minutes * 60)
	{
		return;
	}
	int32 Trips = 0, Idle = 0;
	double Walked = 0;
	for (const FPerson& P : People)
	{
		Trips += P.Trips;
		Walked += P.Walked;
		if (P.Walked < Minutes * 20)
		{
			++Idle;
			UE_LOG(LogTerragen, Warning, TEXT("TRIAL person %d %s only walked %.0f m on %d trips. Path %d of %d, searching %d, resting %d"), int32(&P - People.GetData()), P.Body.IsValid() ? TEXT("with a body") : TEXT("without a body"),
				P.Walked, P.Trips, P.Next, P.Path.Num(), P.Search.IsValid(), P.RestUntil > Time);
		}
	}
	SearchTimes.Sort();
	SearchLengths.Sort();
	const auto Share = [](const TArray<float>& A, float At) { return A.Num() > 0 ? A[FMath::Min(int32(A.Num() * At), A.Num() - 1)] : 0.f; };
	UE_LOG(LogTerragen, Display, TEXT("TRIAL %d people made %d trips and walked %.0f km. %d stood around too much."), People.Num(), Trips, Walked / 1000, Idle);
	UE_LOG(LogTerragen, Display, TEXT("TRIAL %d blocks dropped, %d people changed route. Stuck %d times. No way found %d times. Inside a block %d times, on unwalkable ground %d times. Sank at most %.1f cm."), BlocksDropped, Rerouted, Stuck, NoWay, InsideBlock, Trespasses, WorstSunk);
	UE_LOG(LogTerragen, Display, TEXT("TRIAL %d searches: usual path %.0f m in %.2f ms, slowest 5%% over %.2f ms, longest path %.0f m, slowest %.1f ms. All off the game thread."), SearchTimes.Num(), Share(SearchLengths, 0.5f), Share(SearchTimes, 0.5f), Share(SearchTimes, 0.95f), Share(SearchLengths, 1), Share(SearchTimes, 1));
	UE_LOG(LogTerragen, Display, TEXT("TRIAL per frame: %.3f ms to steer everyone, %.3f ms to move those without bodies"), FollowSeconds * 1000 / Frames, AgentSeconds * 1000 / Frames);
	Finish(Stuck == 0 && InsideBlock == 0 && Idle == 0 && WorstSunk < 20 && Trips > People.Num());
}

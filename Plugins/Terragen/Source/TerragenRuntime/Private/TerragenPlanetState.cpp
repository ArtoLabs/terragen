#include "TerragenPlanetState.h"

#include "Async/ParallelFor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Tasks/Task.h"
#include "TerragenPlanetAsset.h"

namespace
{
	constexpr int32 PatchCells = 16;
	constexpr int32 PatchSide = FTerragenGrid::TileCells / PatchCells;
	constexpr int32 PatchesPerLeaf = PatchSide * PatchSide;
	/** Things get ready this many cm before they come over the horizon */
	constexpr double HorizonMargin = 800;
	/** Distant tiles are looked at once in this many frames */
	constexpr int32 CheckEvery = 8;

	TAutoConsoleVariable<float> CVarBudget(TEXT("Terragen.FrameBudget"), 1.5f, TEXT("Milliseconds per frame Terragen may spend adding loaded tiles and vegetation."));

	TAutoConsoleVariable<int32> CVarNanite(TEXT("Terragen.Nanite"), 0, TEXT("1 draws vegetation with Nanite where a mesh has it. 0 uses ordinary detail levels, which are faster on small graphics cards."));

	void Destroy(UActorComponent* Component)
	{
		if (IsValid(Component) && !Component->IsUnreachable())
		{
			Component->DestroyComponent();
		}
	}

	TArray<FTerragenInstances> BuildPlants(const FTerragenPlanetData& Data, const TArray<FTerragenPlantType>& Types, int32 Leaf)
	{
		TArray<FTerragenInstances> Out;
		TMap<int32, int32> ByType;
		for (int32 Id = Data.TileItems[Leaf]; Id < Data.TileItems[Leaf + 1]; ++Id)
		{
			const int32 Type = Data.Items[Id].Type;
			if (!Types.IsValidIndex(Type) || !Types[Type].Mesh)
			{
				continue;
			}
			int32* Found = ByType.Find(Type);
			const int32 Group = Found ? *Found : ByType.Add(Type, Out.AddDefaulted());
			Out[Group].Type = Type;
			Out[Group].Ids.Add(Id);
			Out[Group].Transforms.Add(Data.ItemTransform(Id, Leaf, Types[Type]));
		}
		return Out;
	}

	/**
	 * How many of each kind grow per square metre in one patch. Every kind costs a component and a draw, so a patch gets at most four kinds
	 * for each biome, and the patches around it get others.
	 */
	TArray<float> ChooseCover(const TArray<FTerragenPlantType>& Types, uint32 Hash)
	{
		constexpr int32 Most = 4;
		TArray<float> Out;
		Out.SetNumZeroed(Types.Num());
		TArray<TPair<float, int32>> Order;
		int32 Biomes = 0;
		for (int32 T = 0; T < Types.Num(); ++T)
		{
			if (Types[T].Mesh && Types[T].PerSquareMetre > 0)
			{
				// Common kinds are more likely to come first
				Order.Add({-FMath::Loge(FMath::Max(TerragenHash::Unit(TerragenHash::Of(Hash, T)), 1e-6f)) / Types[T].PerSquareMetre, T});
				Biomes = FMath::Max(Biomes, Types[T].Biome + 1);
			}
		}
		Order.Sort([](const auto& A, const auto& B) { return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value; });
		for (int32 B = 0; B < Biomes; ++B)
		{
			float All = 0, Chosen = 0;
			TArray<int32, TInlineAllocator<Most>> Kinds;
			for (const TPair<float, int32>& Entry : Order)
			{
				const FTerragenPlantType& Type = Types[Entry.Value];
				if (Type.Biome == B)
				{
					All += Type.PerSquareMetre;
					if (Kinds.Num() < Most)
					{
						Kinds.Add(Entry.Value);
						Chosen += Type.PerSquareMetre;
					}
				}
			}
			for (const int32 T : Kinds)
			{
				Out[T] = Types[T].PerSquareMetre * All / Chosen;
			}
		}
		return Out;
	}

	TArray<FTerragenInstances> BuildCover(const FTerragenPlanetData& Data, const TArray<FTerragenPlantType>& Types, int32 Key, const TArray<FTerragenClearedSite>& Cleared)
	{
		const FTerragenGrid& Grid = Data.Grid;
		const int32 Leaf = Key / PatchesPerLeaf, Patch = Key % PatchesPerLeaf;
		const int32 Face = Leaf / (Grid.FaceTiles * Grid.FaceTiles);
		const int32 Rest = Leaf - Face * Grid.FaceTiles * Grid.FaceTiles;
		const int32 X0 = Rest % Grid.FaceTiles * FTerragenGrid::TileCells + Patch % PatchSide * PatchCells;
		const int32 Y0 = Rest / Grid.FaceTiles * FTerragenGrid::TileCells + Patch / PatchSide * PatchCells;
		const float Area = float(Grid.CellArea(X0 + PatchCells / 2, Y0 + PatchCells / 2) * PatchCells * PatchCells);

		const TArray<float> Density = ChooseCover(Types, TerragenHash::Of(Key, Data.Seed, 76));
		TArray<FTerragenInstances> Out;
		for (int32 T = 0; T < Types.Num(); ++T)
		{
			const FTerragenPlantType& Type = Types[T];
			if (Density[T] <= 0)
			{
				continue;
			}
			FTerragenInstances Group;
			Group.Type = T;
			const uint32 Base = TerragenHash::Of(Key, T, Data.Seed, 77);
			const int32 Count = FMath::FloorToInt32(Density[T] * Area + TerragenHash::Unit(Base));
			const double MinUp = FMath::Cos(FMath::DegreesToRadians(double(Type.MaxSlope)));
			for (int32 I = 0; I < Count; ++I)
			{
				const uint32 H = TerragenHash::Of(Base, I);
				const double GX = X0 + PatchCells * TerragenHash::Unit(H), GY = Y0 + PatchCells * TerragenHash::Unit(TerragenHash::Mix(H + 1));
				// Look a little to one side for the biome, so borders mix instead of ending in a line
				const float Aside = TerragenHash::Unit(TerragenHash::Mix(H + 2)) * UE_TWO_PI, Reach = TerragenHash::Unit(TerragenHash::Mix(H + 3)) * 5;
				const int32 BX = FMath::Clamp(int32(GX + FMath::Cos(Aside) * Reach), 0, Grid.FaceCells - 1), BY = FMath::Clamp(int32(GY + FMath::Sin(Aside) * Reach), 0, Grid.FaceCells - 1);
				if (Data.CellBiome[Grid.CellIndex(Face, BX, BY)] != Type.Biome)
				{
					continue;
				}
				const FVector Dir = FTerragenGrid::FaceDir(Face, GX * 2 / Grid.FaceCells - 1, GY * 2 / Grid.FaceCells - 1);
				if (Type.Clumping > 0 && TerragenHash::Noise(Dir * (Grid.Radius / 350), Data.Seed + 900 + T) < Type.Clumping * 0.9f - 0.45f)
				{
					continue;
				}
				const FTerragenHit Hit = Data.Sample(Dir);
				if (Hit.bWater || (Hit.bNearWater && Hit.Altitude < Hit.WaterAltitude + 15) || (Hit.Normal | Dir) < MinUp)
				{
					continue;
				}
				const FVector Point = Dir * (Grid.Radius + Hit.Altitude);
				if (Cleared.ContainsByPredicate([&Point](const FTerragenClearedSite& Site) { return Site.Contains(Point, 20); }))
				{
					continue;
				}
				Group.Transforms.Add(Data.Place(Dir, TerragenHash::Unit(TerragenHash::Mix(H + 4)), FMath::Lerp(Type.MinScale, Type.MaxScale, TerragenHash::Unit(TerragenHash::Mix(H + 5))), Type));
			}
			if (Group.Transforms.Num() > 0)
			{
				Out.Add(MoveTemp(Group));
			}
		}
		return Out;
	}
}

bool FTerragenClearedSite::Overlaps(const FTerragenClearedSite& Other) const
{
	// Separating axis test in the plane of this site
	const FVector D = Other.Center - Center;
	const FVector Axes[4] = {AxisX, AxisY, Other.AxisX, Other.AxisY};
	for (const FVector& A : Axes)
	{
		const double Mine = FMath::Abs(AxisX | A) * Half.X + FMath::Abs(AxisY | A) * Half.Y;
		const double Theirs = FMath::Abs(Other.AxisX | A) * Other.Half.X + FMath::Abs(Other.AxisY | A) * Other.Half.Y;
		if (FMath::Abs(D | A) > Mine + Theirs)
		{
			return false;
		}
	}
	return (Center | Other.Center) > 0;
}

FTerragenPlanetState::FTerragenPlanetState(ATerragenPlanet& InOwner, UTerragenPlanetAsset& InAsset)
	: Owner(InOwner), Data(InAsset.GetData()), Asset(&InAsset)
{
	bCanDraw = FApp::CanEverRender() && Owner.GetNetMode() != NM_DedicatedServer;
	const FTerragenGrid& Grid = Data->Grid;

	// Height range of every tile, finest first, then each coarser tile from its four children
	Tiles.SetNum(Grid.NumTiles());
	TArray<float> Lowest;
	Lowest.SetNum(Tiles.Num());
	for (int32 Level = Grid.LeafLevel; Level >= 0; --Level)
	{
		const int32 Start = FTerragenGrid::LevelStart(Level);
		ParallelFor(FTerragenGrid::LevelStart(Level + 1) - Start, [&](int32 I)
		{
			int32 Face, L, X, Y;
			FTerragenGrid::SplitTile(Start + I, Face, L, X, Y);
			FTile& Tile = Tiles[Start + I];
			float Low = MAX_flt, High = -MAX_flt;
			if (Level == Grid.LeafLevel)
			{
				for (int32 VY = 0; VY <= FTerragenGrid::TileCells; ++VY)
				{
					for (int32 VX = 0; VX <= FTerragenGrid::TileCells; ++VX)
					{
						const float A = Data->VertAltitude(Grid.VertIndex(Face, X * FTerragenGrid::TileCells + VX, Y * FTerragenGrid::TileCells + VY));
						Low = FMath::Min(Low, A);
						High = FMath::Max(High, A);
					}
				}
			}
			else
			{
				for (int32 K = 0; K < 4; ++K)
				{
					const int32 Child = FTerragenGrid::TileIndex(Face, Level + 1, X * 2 + (K & 1), Y * 2 + (K >> 1));
					Low = FMath::Min(Low, Lowest[Child]);
					High = FMath::Max(High, Tiles[Child].Top);
				}
			}
			Lowest[Start + I] = Low;
			Tile.Top = High;
			const FVector Middle = FTerragenGrid::TileDir(Face, Level, X, Y);
			Tile.Center = Middle * (Grid.Radius + (Low + High) / 2);
			for (int32 K = 0; K < 4; ++K)
			{
				const FVector Corner = FTerragenGrid::FaceDir(Face, 2.0 * (X + (K & 1)) / (1 << Level) - 1, 2.0 * (Y + (K >> 1)) / (1 << Level) - 1);
				Tile.AngularRadius = FMath::Max(Tile.AngularRadius, FMath::Acos(FMath::Clamp(Corner | Middle, -1.0, 1.0)));
				Tile.Radius = FMath::Max3(Tile.Radius, FVector::Dist(Tile.Center, Corner * (Grid.Radius + High)), FVector::Dist(Tile.Center, Corner * (Grid.Radius + Low)));
			}
		});
	}
	Leaves.SetNum(Grid.NumLeafTiles());

	for (const FTerragenPlantType& Type : InAsset.PlantTypes)
	{
		FarthestPlant = FMath::Max(FarthestPlant, Type.DrawDistance);
		if (Type.Mesh)
		{
			TallestPlant = FMath::Max(TallestPlant, float(Type.Mesh->GetBoundingBox().Max.Z) * Type.MaxScale);
		}
	}

	TSharedPtr<FTerragenWalkMap, ESPMode::ThreadSafe> Map = MakeShared<FTerragenWalkMap, ESPMode::ThreadSafe>();
	Map->Grid = Grid;
	Map->Chunks = Data->Walk;
	Walk = Map;
}

FTerragenPlanetState::~FTerragenPlanetState()
{
	for (FTile& Tile : Tiles)
	{
		DropTile(Tile);
	}
	for (FLeaf& Leaf : Leaves)
	{
		Destroy(Leaf.Solid);
		DropPlants(Leaf);
	}
	for (TPair<int32, FCoverPatch>& Patch : Cover)
	{
		DropCover(Patch.Value);
	}
}

FVector FTerragenPlanetState::ToLocal(const FVector& World) const
{
	return Owner.GetActorQuat().UnrotateVector(World - Owner.GetActorLocation());
}

FVector FTerragenPlanetState::ToWorld(const FVector& Local) const
{
	return Owner.GetActorLocation() + Owner.GetActorQuat().RotateVector(Local);
}

bool FTerragenPlanetState::OverBudget() const
{
	return FPlatformTime::Seconds() > Budget;
}

void FTerragenPlanetState::Update()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Terragen_Update);
	Now = FPlatformTime::Seconds();
	Budget = Now + (Shown.Num() == 0 ? 0.02 : CVarBudget.GetValueOnGameThread() / 1000.0);
	Requests.Reset();
	SolidNow.Reset();
	++Frame;
	GatherViews();
	TakeFinished();
	UpdateTiles();
	UpdateSolid();
	UpdatePlants();
	UpdateCover();
	StartRequests();
}

void FTerragenPlanetState::GatherViews()
{
	const UWorld* World = Owner.GetWorld();
	TArray<FVector> Found;
	if (World->IsGameWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (const APlayerController* Player = It->Get(); Player && Player->IsLocalController())
			{
				FVector Location;
				FRotator Rotation;
				Player->GetPlayerViewPoint(Location, Rotation);
				Found.Add(ToLocal(Location));
			}
		}
	}
	else
	{
		for (const FWorldCachedViewInfo& View : World->CachedViewInfoRenderedLastFrame)
		{
			Found.Add(ToLocal(View.ViewToWorld.GetOrigin()));
		}
	}
	// Editor views do not draw every frame, so keep the last ones
	if (Found.Num() > 0)
	{
		Views = MoveTemp(Found);
	}
}

double FTerragenPlanetState::ViewDistance(const FTile& Tile) const
{
	double Best = MAX_dbl;
	for (const FVector& View : Views)
	{
		Best = FMath::Min(Best, FVector::Dist(View, Tile.Center) - Tile.Radius * 0.7);
	}
	return FMath::Max(Best, 0.0);
}

bool FTerragenPlanetState::IsBeyondHorizon(const FTile& Tile, double ExtraHeight, double Ahead) const
{
	const double Ground = Data->Grid.Radius + Data->LowestSurface;
	const double Behind = FMath::Acos(FMath::Clamp(Ground / (Data->Grid.Radius + Tile.Top + ExtraHeight), -1.0, 1.0));
	for (const FVector& View : Views)
	{
		const double Height = FMath::Max(View.Size(), Ground);
		const double Angle = FMath::Acos(FMath::Clamp((View | Tile.Center) / (View.Size() * Tile.Center.Size()), -1.0, 1.0));
		if (Angle - Tile.AngularRadius <= FMath::Acos(Ground / Height) + Behind + 0.01 + Ahead / Data->Grid.Radius)
		{
			return false;
		}
	}
	return true;
}

// ---------------------------------------------------------------- Ground and water tiles

void FTerragenPlanetState::UpdateTiles()
{
	if (!bCanDraw || Views.IsEmpty())
	{
		return;
	}
	ShowNext.Reset();
	for (int32 Face = 0; Face < 6; ++Face)
	{
		Visit(FTerragenGrid::TileIndex(Face, 0, 0, 0), 0, Face, 0, 0);
	}
	for (const int32 Tile : ShowNext)
	{
		Tiles[Tile].bWanted = true;
	}
	for (const int32 Tile : Shown)
	{
		if (!Tiles[Tile].bWanted)
		{
			ShowTile(Tile, false);
		}
	}
	for (const int32 Tile : ShowNext)
	{
		ShowTile(Tile, true);
		Tiles[Tile].bWanted = false;
	}
	Swap(Shown, ShowNext);

	// The six coarsest tiles stay, so there is always something to show
	for (int32 I = 6 + Frame % CheckEvery; I < Tiles.Num(); I += CheckEvery)
	{
		if (Tiles[I].Load == ETerragenLoad::Ready && !Tiles[I].bShown && Now - Tiles[I].LastUsed > 8)
		{
			DropTile(Tiles[I]);
		}
	}
}

bool FTerragenPlanetState::Visit(int32 Tile, int32 Level, int32 Face, int32 X, int32 Y)
{
	FTile& T = Tiles[Tile];
	if (Level == 0 && T.Load == ETerragenLoad::None)
	{
		Requests.Add({-1e9, Tile, FFinished::Show});
	}
	// On a small planet new land comes over the horizon all the time, so it loads a little earlier
	if (IsBeyondHorizon(T, 0, HorizonMargin))
	{
		return true;
	}
	const bool bHidden = IsBeyondHorizon(T);
	const double Distance = ViewDistance(T);
	// The difference between splitting and joining stops tiles from switching to and fro
	T.bSplit = Level < Data->Grid.LeafLevel && Distance < Owner.DetailDistance * Data->Grid.TileWidth(Level) * (T.bSplit ? 1.1 : 1);
	if (T.bSplit)
	{
		// Stays in memory to stand in for finer tiles. Without it a missing one would bring back the coarsest tile, all around the player.
		T.LastUsed = Now;
		if (T.Load == ETerragenLoad::None && Level > 0)
		{
			Requests.Add({Distance + 1500, Tile, FFinished::Show});
		}
		const int32 Mark = ShowNext.Num();
		bool bCovered = true;
		for (int32 K = 0; K < 4; ++K)
		{
			const int32 CX = X * 2 + (K & 1), CY = Y * 2 + (K >> 1);
			bCovered &= Visit(FTerragenGrid::TileIndex(Face, Level + 1, CX, CY), Level + 1, Face, CX, CY);
		}
		if (!bCovered && T.Load == ETerragenLoad::Ready)
		{
			// Keep showing the coarse tile until all four finer ones are here
			ShowNext.SetNum(Mark, EAllowShrinking::No);
			ShowNext.Add(Tile);
			return true;
		}
		return bCovered;
	}
	if (T.Load == ETerragenLoad::Ready)
	{
		T.LastUsed = Now;
		if (!bHidden)
		{
			ShowNext.Add(Tile);
		}
		return true;
	}
	if (T.Load == ETerragenLoad::None && Level > 0)
	{
		Requests.Add({Distance, Tile, FFinished::Show});
	}
	// Land that has only just come over the horizon may be late. That is hard to see, and changing the land in front of it is not.
	return bHidden || ShowLoadedChildren(Level, Face, X, Y) || IsBeyondHorizon(T, 0, -HorizonMargin);
}

bool FTerragenPlanetState::ShowLoadedChildren(int32 Level, int32 Face, int32 X, int32 Y)
{
	if (Level >= Data->Grid.LeafLevel)
	{
		return false;
	}
	bool bAll = true;
	for (int32 K = 0; K < 4; ++K)
	{
		const int32 CX = X * 2 + (K & 1), CY = Y * 2 + (K >> 1);
		const int32 Child = FTerragenGrid::TileIndex(Face, Level + 1, CX, CY);
		if (Tiles[Child].Load == ETerragenLoad::Ready)
		{
			ShowNext.Add(Child);
			Tiles[Child].LastUsed = Now;
		}
		else
		{
			bAll &= ShowLoadedChildren(Level + 1, Face, CX, CY);
		}
	}
	return bAll;
}

void FTerragenPlanetState::ShowTile(int32 Index, bool bShow)
{
	FTile& Tile = Tiles[Index];
	if (Tile.bShown != bShow)
	{
		Tile.bShown = bShow;
		for (UTerragenTileComponent* Component : {Tile.Ground, Tile.Water})
		{
			if (Component)
			{
				Component->SetVisibility(bShow);
			}
		}
	}
}

void FTerragenPlanetState::DropTile(FTile& Tile)
{
	Destroy(Tile.Ground);
	Destroy(Tile.Water);
	Tile.Ground = Tile.Water = nullptr;
	Tile.bShown = false;
	if (Tile.Load == ETerragenLoad::Ready)
	{
		Tile.Load = ETerragenLoad::None;
	}
}

// ---------------------------------------------------------------- Solid ground

void FTerragenPlanetState::LeavesNear(const FVector& Local, double Distance, TArray<int32>& Out) const
{
	Out.Reset();
	const FTerragenGrid& Grid = Data->Grid;
	const auto Add = [&](const FVector& Dir)
	{
		int32 Face, X, Y;
		double FX, FY;
		Grid.Locate(Dir, Face, X, Y, FX, FY);
		Out.AddUnique(Grid.LeafOfCell(Face, X, Y));
	};
	const FVector Up = Local.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
	Add(Up);
	FVector AxisX, AxisY;
	Up.FindBestAxisVectors(AxisX, AxisY);
	// Rings of points no further apart than a third of a tile
	const double Gap = Grid.TileWidth(Grid.LeafLevel) / 3;
	const int32 Rings = FMath::Max(1, FMath::CeilToInt32(Distance / Gap));
	for (int32 Ring = 1; Ring <= Rings; ++Ring)
	{
		const double Angle = FMath::Min(Distance * Ring / Rings / Grid.Radius, UE_DOUBLE_PI);
		const int32 Points = FMath::Max(8, FMath::CeilToInt32(UE_DOUBLE_TWO_PI * Distance * Ring / Rings / Gap));
		for (int32 P = 0; P < Points; ++P)
		{
			const double Turn = UE_DOUBLE_TWO_PI * P / Points;
			Add(Up * FMath::Cos(Angle) + (AxisX * FMath::Cos(Turn) + AxisY * FMath::Sin(Turn)) * FMath::Sin(Angle));
		}
	}
}

bool FTerragenPlanetState::IsSolid(const FVector& Local, double Distance) const
{
	TArray<int32> Near;
	LeavesNear(Local, Distance, Near);
	for (const int32 Leaf : Near)
	{
		if (!Leaves[Leaf].Solid)
		{
			return false;
		}
	}
	return true;
}

void FTerragenPlanetState::MakeSolid(int32 Index, const FTerragenTileShape& Shape)
{
	FLeaf& Leaf = Leaves[Index];
	Leaf.SolidLoad = ETerragenLoad::Ready;
	if (!Leaf.Solid)
	{
		Leaf.LastSolid = FPlatformTime::Seconds();
		Leaf.Solid = NewObject<UTerragenCollisionComponent>(&Owner, NAME_None, RF_Transient);
		Leaf.Solid->SetShape(Shape);
		Leaf.Solid->SetupAttachment(Owner.GetRootComponent());
		Leaf.Solid->RegisterComponent();
	}
}

void FTerragenPlanetState::LoadSolidNow(const FVector& Local, double Distance)
{
	TArray<int32> Near;
	LeavesNear(Local, Distance, Near);
	Near.RemoveAll([this](int32 Leaf) { return Leaves[Leaf].Solid != nullptr; });
	TArray<FTerragenTileShape> Shapes;
	Shapes.SetNum(Near.Num());
	ParallelFor(Near.Num(), [&](int32 I) { Shapes[I] = FTerragenTileShape::Build(*Data, Near[I]); });
	for (int32 I = 0; I < Near.Num(); ++I)
	{
		MakeSolid(Near[I], Shapes[I]);
	}
}

void FTerragenPlanetState::UpdateSolid()
{
	const UWorld* World = Owner.GetWorld();
	if (World->IsGameWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APawn* Pawn = It->IsValid() ? It->Get()->GetPawn() : nullptr;
			if (Pawn && !Sources.ContainsByPredicate([Pawn](const FSource& S) { return S.Actor == Pawn; }))
			{
				Sources.AddDefaulted_GetRef().Actor = Pawn;
			}
		}
	}
	Sources.RemoveAll([](const FSource& S) { return !S.Actor.IsValid() || (!S.bAdded && !CastChecked<APawn>(S.Actor.Get())->IsPlayerControlled()); });

	TArray<int32> Near;
	const auto Want = [&](const FVector& Local, double Distance)
	{
		LeavesNear(Local, FMath::Min(Distance, 1000.0), Near);
		for (const int32 Leaf : Near)
		{
			Leaves[Leaf].LastClose = Now;
		}
		LeavesNear(Local, Distance, Near);
		for (const int32 Leaf : Near)
		{
			if (Leaves[Leaf].LastSolid != Now)
			{
				Leaves[Leaf].LastSolid = Now;
				SolidNow.Add(Leaf);
			}
			if (Leaves[Leaf].SolidLoad == ETerragenLoad::None)
			{
				Requests.Add({FVector::Dist(Tiles[LeafStart() + Leaf].Center, Local) - 1e7, Leaf, FFinished::Solid});
			}
		}
	};
	for (const FSource& Source : Sources)
	{
		Want(ToLocal(Source.Actor->GetActorLocation()), Source.Radius > 0 ? Source.Radius : Owner.CollisionDistance * 100);
	}
	if (!World->IsGameWorld())
	{
		// Lets the editor drop and snap things onto the ground
		for (const FVector& View : Views)
		{
			if (View.Size() - Data->Grid.Radius < 20000)
			{
				Want(View, Owner.CollisionDistance * 100);
			}
		}
	}
	for (int32 I = Frame % CheckEvery; I < Leaves.Num(); I += CheckEvery)
	{
		FLeaf& Leaf = Leaves[I];
		if (Leaf.Solid && Now - Leaf.LastSolid > 6)
		{
			Destroy(Leaf.Solid);
			Leaf.Solid = nullptr;
			Leaf.SolidLoad = ETerragenLoad::None;
		}
	}
	// Tell the game about each source once its surroundings turn solid. Listeners may change Sources.
	TArray<AActor*, TInlineAllocator<4>> NowReady;
	for (FSource& Source : Sources)
	{
		const bool bReady = IsSolid(ToLocal(Source.Actor->GetActorLocation()), 100);
		if (bReady && !Source.bReady)
		{
			NowReady.Add(Source.Actor.Get());
		}
		Source.bReady = bReady;
	}
	for (AActor* Actor : NowReady)
	{
		Owner.OnAreaReady.Broadcast(Actor);
	}
}

// ---------------------------------------------------------------- Trees, bushes and rocks

UInstancedStaticMeshComponent* FTerragenPlanetState::MakeInstances(const FTerragenPlantType& Type, const TArray<FTransform>& Transforms, bool bSolid)
{
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(&Owner, NAME_None, RF_Transient);
	C->PrimaryComponentTick.bCanEverTick = false;
	C->SetMobility(EComponentMobility::Static);
	C->SetLightmapType(ELightmapType::ForceVolumetric);
	C->SetStaticMesh(Type.Mesh);
	C->SetForceDisableNanite(CVarNanite.GetValueOnGameThread() == 0);
	C->bUseGpuLodSelection = true;
	C->bHasPerInstanceHitProxies = false;
	C->SetCanEverAffectNavigation(false);
	C->SetGenerateOverlapEvents(false);
	C->bAffectDistanceFieldLighting = Type.Layer != ETerragenLayer::GroundCover;
	C->SetCastShadow(Type.bCastShadow);
	if (Type.FirstDetailLevel > 0)
	{
		C->bOverrideMinLOD = true;
		C->MinLOD = FMath::Min(Type.FirstDetailLevel, Type.Mesh->GetNumLODs() - 1);
	}
	const double Distance = Type.Layer == ETerragenLayer::GroundCover ? Owner.GroundCoverDistance * 100 : Type.DrawDistance * Owner.VegetationDistance;
	C->SetCullDistances(int32(Distance * 0.75), int32(Distance));
	C->WorldPositionOffsetDisableDistance = Type.bFacesCamera ? 0 : int32(Owner.WindDistance * 100);
	C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	C->SetCollisionEnabled(bSolid ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	C->SetupAttachment(Owner.GetRootComponent());
	if (Transforms.Num() > 0)
	{
		C->AddInstances(Transforms, false, false, false);
	}
	C->RegisterComponent();
	return C;
}

void FTerragenPlanetState::FillPlants(FPlantGroup& Group)
{
	TArray<FTransform> Left;
	Left.Reserve(Group.Instances.Ids.Num());
	for (int32 I = 0; I < Group.Instances.Ids.Num(); ++I)
	{
		if (!Removed.Contains(Group.Instances.Ids[I]))
		{
			Left.Add(Group.Instances.Transforms[I]);
		}
	}
	Group.Component->ClearInstances();
	Group.Component->AddInstances(Left, false, false, false);
}

void FTerragenPlanetState::DropPlants(FLeaf& Leaf)
{
	for (FPlantGroup& Group : Leaf.Plants)
	{
		ComponentGroups.Remove(Group.Component);
		Destroy(Group.Component);
	}
	Leaf.Plants.Empty();
	if (Leaf.PlantLoad == ETerragenLoad::Ready)
	{
		Leaf.PlantLoad = ETerragenLoad::None;
	}
}

void FTerragenPlanetState::UpdatePlants()
{
	const TArray<FTerragenPlantType>& Types = Asset->PlantTypes;
	const double Farthest = FarthestPlant * Owner.VegetationDistance;
	const auto DistanceTo = [&](int32 Index) { return bCanDraw && Views.Num() > 0 ? ViewDistance(Tiles[LeafStart() + Index]) : MAX_dbl; };
	const auto IsNear = [&](int32 Index, double Distance) { return Distance < Farthest && !IsBeyondHorizon(Tiles[LeafStart() + Index], TallestPlant, HorizonMargin); };
	const auto List = [&](int32 Index)
	{
		if (!Leaves[Index].bListed && Data->TileItems[Index] != Data->TileItems[Index + 1])
		{
			Leaves[Index].bListed = true;
			NearPlants.Add(Index);
		}
	};
	for (const int32 Index : SolidNow)
	{
		List(Index);
	}
	// A large planet has tens of thousands of leaves, and nearly all of them are far away
	for (int32 Index = Frame % CheckEvery; Index < Leaves.Num(); Index += CheckEvery)
	{
		if (IsNear(Index, DistanceTo(Index)))
		{
			List(Index);
		}
	}
	for (int32 Next = NearPlants.Num() - 1; Next >= 0; --Next)
	{
		const int32 Index = NearPlants[Next];
		FLeaf& Leaf = Leaves[Index];
		const bool bSolid = Leaf.LastSolid == Now;
		const double Distance = DistanceTo(Index);
		const bool bNear = IsNear(Index, Distance);
		if (Leaf.PlantLoad == ETerragenLoad::None)
		{
			if (bNear || bSolid)
			{
				Requests.Add({bSolid ? -1e6 : Distance + 2000, Index, FFinished::Plant});
			}
			else
			{
				Leaf.bListed = false;
				NearPlants.RemoveAtSwap(Next, EAllowShrinking::No);
			}
			continue;
		}
		if (Leaf.PlantLoad != ETerragenLoad::Ready)
		{
			continue;
		}
		if (!bSolid && Distance > Farthest * 1.2 + 1000)
		{
			DropPlants(Leaf);
			continue;
		}
		for (int32 G = 0; G < Leaf.Plants.Num(); ++G)
		{
			FPlantGroup& Group = Leaf.Plants[G];
			const FTerragenPlantType& Type = Types[Group.Instances.Type];
			const double Reach = Type.DrawDistance * Owner.VegetationDistance;
			const bool bGroupSolid = bSolid && Type.bCollision;
			const bool bWant = bGroupSolid || (bNear && Distance < Reach);
			// Trunks turn solid a few at a time, well before anyone gets there. Right beside someone there is no time for that.
			const bool bMayStart = !OverBudget() || (bGroupSolid && Leaf.LastClose == Now);
			if (bWant && !Group.Component)
			{
				if (bMayStart)
				{
					Group.Component = MakeInstances(Type, {}, bGroupSolid);
					Group.bSolid = bGroupSolid;
					FillPlants(Group);
					ComponentGroups.Add(Group.Component, {Index, G});
				}
			}
			else if (!bWant && Group.Component && (Distance > Reach * 1.1 + 500 || !bNear))
			{
				ComponentGroups.Remove(Group.Component);
				Destroy(Group.Component);
				Group.Component = nullptr;
			}
			else if (Group.Component && bMayStart && Group.bSolid != bGroupSolid && (bGroupSolid || Now - Leaf.LastSolid > 6))
			{
				Group.bSolid = bGroupSolid;
				Group.Component->SetCollisionEnabled(bGroupSolid ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
			}
		}
	}
}

// ---------------------------------------------------------------- Grass and small plants

void FTerragenPlanetState::DropCover(FCoverPatch& Patch)
{
	for (UInstancedStaticMeshComponent* Component : Patch.Components)
	{
		Destroy(Component);
	}
	Patch.Components.Empty();
}

void FTerragenPlanetState::UpdateCover()
{
	const double Reach = Owner.GroundCoverDistance * 100;
	const FTerragenGrid& Grid = Data->Grid;
	const double PatchWidth = Grid.TileWidth(Grid.LeafLevel) / PatchSide;
	const auto PatchDistance = [&](int32 Key)
	{
		const int32 Leaf = Key / PatchesPerLeaf, Patch = Key % PatchesPerLeaf;
		const int32 Face = Leaf / (Grid.FaceTiles * Grid.FaceTiles), Rest = Leaf % (Grid.FaceTiles * Grid.FaceTiles);
		const int32 Side = Grid.FaceTiles * PatchSide;
		const FVector Dir = FTerragenGrid::FaceDir(Face, (2.0 * (Rest % Grid.FaceTiles * PatchSide + Patch % PatchSide) + 1) / Side - 1, (2.0 * (Rest / Grid.FaceTiles * PatchSide + Patch / PatchSide) + 1) / Side - 1);
		const FVector Point = Dir * (Grid.Radius + Data->Sample(Dir, false).Altitude);
		double Best = MAX_dbl;
		for (const FVector& View : Views)
		{
			Best = FMath::Min(Best, FVector::Dist(View, Point));
		}
		return Best - PatchWidth * 0.7;
	};
	if (bCanDraw && Reach > 0 && Asset->GroundCoverTypes.Num() > 0)
	{
		TArray<int32> Near;
		for (const FVector& View : Views)
		{
			if (View.Size() - Grid.Radius - Data->HighestGround > Reach)
			{
				continue;
			}
			LeavesNear(View, Reach, Near);
			for (const int32 Leaf : Near)
			{
				for (int32 P = 0; P < PatchesPerLeaf; ++P)
				{
					const int32 Key = Leaf * PatchesPerLeaf + P;
					const FCoverPatch* Patch = Cover.Find(Key);
					if (Patch && Patch->Load != ETerragenLoad::None)
					{
						continue;
					}
					const double Distance = PatchDistance(Key);
					if (Distance < Reach)
					{
						Requests.Add({Distance + 3000, Key, FFinished::Cover});
					}
				}
			}
		}
	}
	for (auto It = Cover.CreateIterator(); It; ++It)
	{
		if (It.Value().Load != ETerragenLoad::Loading && PatchDistance(It.Key()) > Reach * 1.15 + 200)
		{
			DropCover(It.Value());
			It.RemoveCurrent();
		}
	}
}

void FTerragenPlanetState::RefreshCover(const FTerragenClearedSite& Site)
{
	for (TPair<int32, FCoverPatch>& Patch : Cover)
	{
		const int32 Leaf = Patch.Key / PatchesPerLeaf;
		const FTile& Tile = Tiles[LeafStart() + Leaf];
		if (FVector::Dist(Tile.Center, Site.Center) < Tile.Radius + Site.Half.Size())
		{
			// Old grass stays until the new patch arrives. Anything still being built is out of date.
			Patch.Value.Load = ETerragenLoad::None;
			Patch.Value.Order = 0;
		}
	}
}

// ---------------------------------------------------------------- Background work

void FTerragenPlanetState::StartRequests()
{
	const int32 MaxInFlight = FMath::Clamp(FTaskGraphInterface::Get().GetNumWorkerThreads() - 2, 2, 8);
	if (InFlight >= MaxInFlight || Requests.IsEmpty())
	{
		return;
	}
	Requests.Sort([](const FRequest& A, const FRequest& B) { return A.Priority < B.Priority; });
	for (const FRequest& Request : Requests)
	{
		if (InFlight >= MaxInFlight)
		{
			break;
		}
		switch (Request.Kind)
		{
		case FFinished::Show:
			if (Tiles[Request.Tile].Load == ETerragenLoad::None)
			{
				Tiles[Request.Tile].Load = ETerragenLoad::Loading;
				Start(Request.Tile, Request.Kind);
			}
			break;
		case FFinished::Solid:
			if (Leaves[Request.Tile].SolidLoad == ETerragenLoad::None)
			{
				Leaves[Request.Tile].SolidLoad = ETerragenLoad::Loading;
				Start(Request.Tile, Request.Kind);
			}
			break;
		case FFinished::Plant:
			if (Leaves[Request.Tile].PlantLoad == ETerragenLoad::None)
			{
				Leaves[Request.Tile].PlantLoad = ETerragenLoad::Loading;
				Start(Request.Tile, Request.Kind);
			}
			break;
		case FFinished::Cover:
			FCoverPatch& Patch = Cover.FindOrAdd(Request.Tile);
			if (Patch.Load == ETerragenLoad::None)
			{
				Patch.Load = ETerragenLoad::Loading;
				Patch.Order = ++CoverOrder;
				Start(Request.Tile, Request.Kind, Patch.Order);
			}
			break;
		}
	}
}

void FTerragenPlanetState::Start(int32 Tile, decltype(FFinished::Kind) Kind, uint32 Order)
{
	++InFlight;
	const UE::Tasks::ETaskPriority Priority = Kind == FFinished::Solid ? UE::Tasks::ETaskPriority::Normal : UE::Tasks::ETaskPriority::BackgroundNormal;
	// The task keeps its own hold on everything it reads, so the planet may disappear while it runs
	UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Tile, Kind, Order, Data = Data, Finished = Finished,
			Sizes = Kind == FFinished::Show ? Asset->SurfaceTileSizes : TArray<float>(),
			Types = Kind == FFinished::Plant ? Asset->PlantTypes : Kind == FFinished::Cover ? Asset->GroundCoverTypes : TArray<FTerragenPlantType>(),
			Sites = Kind == FFinished::Cover ? Cleared : TArray<FTerragenClearedSite>()]
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(Terragen_Build);
			FFinished Out;
			Out.Tile = Tile;
			Out.Kind = Kind;
			Out.Order = Order;
			switch (Kind)
			{
			case FFinished::Show:
				Out.Ground = FTerragenTileMesh::BuildGround(*Data, Tile, Sizes);
				Out.Water = FTerragenTileMesh::BuildWater(*Data, Tile);
				break;
			case FFinished::Solid:
				Out.Shape = FTerragenTileShape::Build(*Data, Tile);
				break;
			case FFinished::Plant:
				Out.Plants = BuildPlants(*Data, Types, Tile);
				break;
			case FFinished::Cover:
				Out.Plants = BuildCover(*Data, Types, Tile, Sites);
				break;
			}
			Finished->Enqueue(MoveTemp(Out));
		}, Priority);
}

void FTerragenPlanetState::TakeFinished()
{
	const auto MakeTile = [this](const TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe>& Mesh, UMaterialInterface* Material, bool bShadow)
	{
		UTerragenTileComponent* C = NewObject<UTerragenTileComponent>(&Owner, NAME_None, RF_Transient);
		Mesh->Upload();
		C->Mesh = Mesh;
		C->Material = Material;
		for (int32 I = 0; I < 8; ++I)
		{
			C->SetCustomPrimitiveDataFloat(I, Mesh->Slices[I]);
			C->SetCustomPrimitiveDataFloat(8 + I, Mesh->TileSizes[I]);
		}
		C->SetCustomPrimitiveDataFloat(16, float(Asset->GetData()->Grid.Radius));
		C->SetCastShadow(bShadow);
		C->SetVisibleFlag(false);
		C->SetupAttachment(Owner.GetRootComponent());
		C->RegisterComponent();
		return C;
	};
	FFinished Done;
	while (!OverBudget() && Finished->Dequeue(Done))
	{
		--InFlight;
		switch (Done.Kind)
		{
		case FFinished::Show:
		{
			FTile& Tile = Tiles[Done.Tile];
			Tile.Load = ETerragenLoad::Ready;
			Tile.LastUsed = Now;
			Tile.Ground = MakeTile(Done.Ground, Asset->GroundMaterial, true);
			Tile.Water = Done.Water ? MakeTile(Done.Water, Asset->WaterMaterial, false) : nullptr;
			break;
		}
		case FFinished::Solid:
			MakeSolid(Done.Tile, Done.Shape);
			break;
		case FFinished::Plant:
		{
			FLeaf& Leaf = Leaves[Done.Tile];
			Leaf.PlantLoad = ETerragenLoad::Ready;
			for (FTerragenInstances& Instances : Done.Plants)
			{
				Leaf.Plants.AddDefaulted_GetRef().Instances = MoveTemp(Instances);
			}
			break;
		}
		case FFinished::Cover:
			FCoverPatch* Patch = Cover.Find(Done.Tile);
			if (Patch && Patch->Order == Done.Order && Patch->Load == ETerragenLoad::Loading)
			{
				DropCover(*Patch);
				Patch->Load = ETerragenLoad::Ready;
				for (const FTerragenInstances& Instances : Done.Plants)
				{
					Patch->Components.Add(MakeInstances(Asset->GroundCoverTypes[Instances.Type], Instances.Transforms, false));
				}
			}
			break;
		}
		Done = FFinished();
	}
}

// ---------------------------------------------------------------- Clearing and restoring

FTerragenClearedSite FTerragenPlanetState::MakeSite(const FTerragenFootprint& Footprint) const
{
	FTerragenClearedSite Site;
	const FVector Up = ToLocal(Footprint.Center).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
	Site.Center = Up * (Data->Grid.Radius + Data->Sample(Up, false).Altitude);
	FVector X = Owner.GetActorQuat().UnrotateVector(Footprint.Heading);
	X -= Up * (X | Up);
	if (!X.Normalize(1e-6))
	{
		FVector Unused;
		Up.FindBestAxisVectors(X, Unused);
	}
	Site.AxisX = X;
	Site.AxisY = Up ^ X;
	Site.Half = FVector2D(FMath::Abs(Footprint.Size.X), FMath::Abs(Footprint.Size.Y)) / 2;
	return Site;
}

void FTerragenPlanetState::ItemsOn(const FTerragenClearedSite& Site, TArray<int32>& Out) const
{
	Out.Reset();
	const TArray<FTerragenPlantType>& Types = Asset->PlantTypes;
	const double Height = Site.Center.Size();
	// Plants that stand just outside still block the cell under them, which may reach inside
	const double HalfCell = Data->Grid.TileWidth(Data->Grid.LeafLevel) / FTerragenGrid::TileCells * 0.71;
	TArray<int32> Near;
	LeavesNear(Site.Center, Site.Half.Size() + 500, Near);
	for (const int32 Leaf : Near)
	{
		for (int32 Id = Data->TileItems[Leaf]; Id < Data->TileItems[Leaf + 1]; ++Id)
		{
			const FTerragenItem& Item = Data->Items[Id];
			const double Radius = Types.IsValidIndex(Item.Type) ? Types[Item.Type].BlockRadius * Types[Item.Type].ScaleOf(Item.Scale) : 0;
			const double Margin = Radius > 0 ? FMath::Max(Radius, HalfCell) : 0;
			if (Site.Contains(Data->ItemDir(Id, Leaf) * Height, Margin))
			{
				Out.Add(Id);
			}
		}
	}
}

void FTerragenPlanetState::SetRemoved(const TArray<int32>& Ids, bool bRemove)
{
	const TArray<FTerragenPlantType>& Types = Asset->PlantTypes;
	TSet<TPair<int32, int32>> Groups;
	TSet<int32> Cells;
	TSet<int32> NearLeaves;
	TArray<int32> Scratch;
	for (const int32 Id : Ids)
	{
		if (!Data->Items.IsValidIndex(Id) || Removed.Contains(Id) == bRemove || !Types.IsValidIndex(Data->Items[Id].Type))
		{
			continue;
		}
		if (bRemove)
		{
			Removed.Add(Id);
		}
		else
		{
			Removed.Remove(Id);
		}
		const int32 Leaf = Data->TileOfItem(Id);
		const FTerragenPlantType& Type = Types[Data->Items[Id].Type];
		Groups.Add({Leaf, Data->Items[Id].Type});
		if (Type.BlockRadius > 0)
		{
			Data->BlockedCells(Id, Leaf, Type, Scratch);
			Cells.Append(Scratch);
			LeavesNear(Data->ItemDir(Id, Leaf), 1000, Scratch);
			NearLeaves.Append(Scratch);
		}
	}
	for (const TPair<int32, int32>& Key : Groups)
	{
		for (FPlantGroup& Group : Leaves[Key.Key].Plants)
		{
			if (Group.Instances.Type == Key.Value && Group.Component)
			{
				FillPlants(Group);
			}
		}
	}
	if (Cells.IsEmpty())
	{
		return;
	}

	// A freed cell may still be covered by a neighbour that is standing
	const FTerragenGrid& Grid = Data->Grid;
	FBox Box(ForceInit);
	for (const int32 Cell : Cells)
	{
		Box += Grid.CellDir(Cell) * Grid.Radius;
	}
	TSet<int32> Blocked;
	for (const int32 Leaf : NearLeaves)
	{
		for (int32 Id = Data->TileItems[Leaf]; Id < Data->TileItems[Leaf + 1]; ++Id)
		{
			const FTerragenItem& Item = Data->Items[Id];
			const float Radius = Types.IsValidIndex(Item.Type) ? Types[Item.Type].BlockRadius * Types[Item.Type].ScaleOf(Item.Scale) : 0;
			if (Radius > 0 && !Removed.Contains(Id) && Box.ComputeSquaredDistanceToPoint(Data->ItemDir(Id, Leaf) * Grid.Radius) < FMath::Square(Radius + 100))
			{
				Data->BlockedCells(Id, Leaf, Types[Item.Type], Scratch);
				Blocked.Append(Scratch);
			}
		}
	}

	TSharedPtr<FTerragenWalkMap, ESPMode::ThreadSafe> Next = MakeShared<FTerragenWalkMap, ESPMode::ThreadSafe>(*Walk);
	++Next->Version;
	TMap<int32, TSharedPtr<FTerragenWalkChunk, ESPMode::ThreadSafe>> Changed;
	TArray<FTerragenCellId> ChangedCells;
	for (const int32 Cell : Cells)
	{
		int32 Face, X, Y;
		Grid.SplitCell(Cell, Face, X, Y);
		const int32 Leaf = Grid.LeafOfCell(Face, X, Y);
		TSharedPtr<FTerragenWalkChunk, ESPMode::ThreadSafe>& Chunk = Changed.FindOrAdd(Leaf);
		if (!Chunk)
		{
			Chunk = MakeShared<FTerragenWalkChunk, ESPMode::ThreadSafe>(*Next->Chunks[Leaf]);
			Next->Chunks[Leaf] = Chunk;
		}
		uint8& Flags = Chunk->Flags[((Y & 63) << 6) + (X & 63)];
		const uint8 New = Blocked.Contains(Cell) ? Flags | uint8(ETerragenWalkFlags::BlockedByVegetation) : Flags & ~uint8(ETerragenWalkFlags::BlockedByVegetation);
		if (New != Flags)
		{
			Flags = New;
			ChangedCells.Add(Grid.ToId(Cell));
		}
	}
	{
		FScopeLock Lock(&WalkLock);
		Walk = Next;
	}
	if (ChangedCells.Num() > 0)
	{
		Owner.OnWalkMapChanged.Broadcast(ChangedCells);
	}
}

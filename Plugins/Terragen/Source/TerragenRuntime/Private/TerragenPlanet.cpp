#include "TerragenPlanet.h"

#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TerragenBiome.h"
#include "TerragenPlanetAsset.h"
#include "TerragenPlanetState.h"

ATerragenPlanet::ATerragenPlanet()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Center"));
	RootComponent->SetMobility(EComponentMobility::Static);
#if WITH_EDITORONLY_DATA
	bIsSpatiallyLoaded = false;
#endif
}

ATerragenPlanet::~ATerragenPlanet() = default;

void ATerragenPlanet::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	if (UTerragenSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<UTerragenSubsystem>() : nullptr)
	{
		Subsystem->Planets.AddUnique(this);
	}
}

void ATerragenPlanet::PostUnregisterAllComponents()
{
	State.Reset();
	if (UTerragenSubsystem* Subsystem = GetWorld() ? GetWorld()->GetSubsystem<UTerragenSubsystem>() : nullptr)
	{
		Subsystem->Planets.Remove(this);
	}
	Super::PostUnregisterAllComponents();
}

void ATerragenPlanet::BeginPlay()
{
	Super::BeginPlay();
	// Ground must be solid before anyone spawns on it
	if (EnsureState())
	{
		for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
		{
			LoadAreaNow(It->GetActorLocation(), 300);
		}
		for (TActorIterator<APawn> It(GetWorld()); It; ++It)
		{
			LoadAreaNow(It->GetActorLocation(), 300);
		}
	}
}

#if WITH_EDITOR
void ATerragenPlanet::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	SetActorScale3D(FVector::OneVector);
	State.Reset();
}

bool ATerragenPlanet::GetReferencedContentObjects(TArray<UObject*>& Objects) const
{
	Super::GetReferencedContentObjects(Objects);
	if (Planet)
	{
		Objects.Add(Planet);
	}
	return true;
}
#endif

bool ATerragenPlanet::EnsureState()
{
	UTerragenPlanetAsset* Wanted = Planet && Planet->GetData() ? Planet.Get() : nullptr;
	if (State && (State->Asset != Wanted || !Wanted || State->Data != Wanted->GetData()))
	{
		State.Reset();
	}
	if (!State && Wanted && GetWorld() && RootComponent && RootComponent->IsRegistered())
	{
		State = MakePimpl<FTerragenPlanetState>(*this, *Wanted);
	}
	return State.IsValid();
}

FTerragenPlanetState* ATerragenPlanet::GetState() const
{
	return const_cast<ATerragenPlanet*>(this)->EnsureState() ? State.Get() : nullptr;
}

void ATerragenPlanet::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const double Start = FPlatformTime::Seconds();
	if (EnsureState())
	{
		State->Update();
	}
	UpdateTime = float((FPlatformTime::Seconds() - Start) * 1000);
}

// ---------------------------------------------------------------- Asking about a place

bool ATerragenPlanet::HasPlanet() const
{
	return GetData().IsValid();
}

TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe> ATerragenPlanet::GetData() const
{
	return Planet ? Planet->GetData() : nullptr;
}

double ATerragenPlanet::GetSeaLevelRadius() const
{
	const auto Data = GetData();
	return Data ? Data->Grid.Radius : 0;
}

FVector ATerragenPlanet::GetUpVector(const FVector& Location) const
{
	return (Location - GetActorLocation()).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
}

FTerragenSurfaceSample ATerragenPlanet::SampleSurface(const FVector& Location) const
{
	FTerragenSurfaceSample Out;
	const auto Data = GetData();
	if (!Data)
	{
		return Out;
	}
	const FQuat Turn = GetActorQuat();
	const FVector Dir = Turn.UnrotateVector(Location - GetActorLocation()).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
	const FTerragenHit Hit = Data->Sample(Dir);
	const int32 Cell = Data->Grid.CellIndex(Hit.Face, Hit.X, Hit.Y);

	Out.bValid = true;
	Out.Position = GetActorLocation() + Turn.RotateVector(Dir * (Data->Grid.Radius + Hit.Altitude));
	Out.Normal = Turn.RotateVector(Hit.Normal);
	Out.Up = Turn.RotateVector(Dir);
	Out.SlopeDegrees = float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Hit.Normal | Dir, -1.0, 1.0))));
	Out.Altitude = Hit.Altitude;
	Out.WaterDepth = Hit.bWater ? Hit.WaterAltitude - Hit.Altitude : 0;
	Out.Cell = Data->Grid.ToId(Cell);
	const uint8 Biome = Data->CellBiome[Cell];
	if (Biome != FTerragenPlanetData::NoBiome)
	{
		Out.BiomeIndex = Biome;
		Out.Biome = Planet->Biomes.IsValidIndex(Biome) ? Planet->Biomes[Biome] : nullptr;
	}
	if (const uint8 Flow = Data->CellFlow[Cell])
	{
		FVector N, U, V;
		FTerragenGrid::FaceAxes(Hit.Face, N, U, V);
		const double Angle = (Flow - 1) / 255.0 * UE_DOUBLE_TWO_PI;
		const FVector Along = U * FMath::Cos(Angle) + V * FMath::Sin(Angle);
		Out.FlowDirection = Turn.RotateVector((Along - Dir * (Along | Dir)).GetSafeNormal());
	}
	if (const auto Map = AcquireWalkMap())
	{
		const FTerragenWalkCell Walk = Map->Get(Cell);
		Out.bWalkable = Walk.IsWalkable();
		Out.WalkFlags = Walk.Flags;
		Out.Region = Walk.Region;
	}
	return Out;
}

FTransform ATerragenPlanet::MakeLocalFrame(const FVector& Location, const FVector& Heading) const
{
	const FTerragenSurfaceSample Sample = SampleSurface(Location);
	if (!Sample.bValid)
	{
		return FTransform(Location);
	}
	FVector X = Heading - Sample.Up * (Heading | Sample.Up);
	if (!X.Normalize(1e-6))
	{
		FVector Unused;
		Sample.Up.FindBestAxisVectors(X, Unused);
	}
	return FTransform(FRotationMatrix::MakeFromZX(Sample.Up, X).ToQuat(), Sample.Position);
}

FTerragenSiteReport ATerragenPlanet::SampleFootprint(const FTerragenFootprint& Footprint) const
{
	FTerragenSiteReport Out;
	const FTerragenPlanetState* S = GetState();
	if (!S)
	{
		return Out;
	}
	const FTerragenClearedSite Site = S->MakeSite(Footprint);
	const int32 NX = FMath::Clamp(FMath::CeilToInt32(Site.Half.X * 2 / 50), 1, 400), NY = FMath::Clamp(FMath::CeilToInt32(Site.Half.Y * 2 / 50), 1, 400);
	Out.bValid = true;
	Out.LowestGround = MAX_flt;
	Out.HighestGround = -MAX_flt;
	double LeastUp = 1;
	for (int32 Y = 0; Y <= NY; ++Y)
	{
		for (int32 X = 0; X <= NX; ++X)
		{
			const FVector Dir = (Site.Center + Site.AxisX * (Site.Half.X * (2.0 * X / NX - 1)) + Site.AxisY * (Site.Half.Y * (2.0 * Y / NY - 1))).GetSafeNormal();
			const FTerragenHit Hit = S->Data->Sample(Dir);
			Out.LowestGround = FMath::Min(Out.LowestGround, Hit.Altitude);
			Out.HighestGround = FMath::Max(Out.HighestGround, Hit.Altitude);
			Out.DeepestWater = FMath::Max(Out.DeepestWater, Hit.bWater ? Hit.WaterAltitude - Hit.Altitude : 0.f);
			LeastUp = FMath::Min(LeastUp, Hit.Normal | Dir);
		}
	}
	Out.SteepestSlopeDegrees = float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(LeastUp, -1.0, 1.0))));
	TArray<int32> Items;
	S->ItemsOn(Site, Items);
	for (const int32 Id : Items)
	{
		if (!S->Removed.Contains(Id))
		{
			Out.Vegetation.Add(Id);
		}
	}
	return Out;
}

FTerragenRiverNetwork ATerragenPlanet::GetRiverNetwork() const
{
	FTerragenRiverNetwork Out;
	if (const auto Data = GetData())
	{
		Out.Rivers = Data->Rivers;
		Out.Lakes = Data->Lakes;
	}
	return Out;
}

// ---------------------------------------------------------------- Walking map

FTerragenCellId ATerragenPlanet::CellAt(const FVector& Location) const
{
	const auto Data = GetData();
	return Data ? Data->Grid.ToId(Data->Grid.CellAtDir(GetActorQuat().UnrotateVector(Location - GetActorLocation()).GetSafeNormal())) : FTerragenCellId();
}

FVector ATerragenPlanet::CellCenter(FTerragenCellId Cell) const
{
	const auto Data = GetData();
	const int32 Index = Data ? Data->Grid.FromId(Cell) : INDEX_NONE;
	if (Index == INDEX_NONE)
	{
		return GetActorLocation();
	}
	const FVector Dir = Data->Grid.CellDir(Index);
	return GetActorLocation() + GetActorQuat().RotateVector(Dir * (Data->Grid.Radius + Data->Sample(Dir, false).Altitude));
}

TArray<FTerragenCellId> ATerragenPlanet::GetNeighbours(FTerragenCellId Cell) const
{
	TArray<FTerragenCellId> Out;
	const auto Data = GetData();
	const int32 Index = Data ? Data->Grid.FromId(Cell) : INDEX_NONE;
	if (Index != INDEX_NONE)
	{
		int32 Near[8];
		const int32 Count = Data->Grid.GetNeighbours(Index, Near);
		for (int32 K = 0; K < Count; ++K)
		{
			Out.Add(Data->Grid.ToId(Near[K]));
		}
	}
	return Out;
}

bool ATerragenPlanet::GetCell(FTerragenCellId Cell, bool& bWalkable, int32& Flags, int32& Cost, int32& Region) const
{
	bWalkable = false;
	Flags = Cost = Region = 0;
	const auto Map = AcquireWalkMap();
	const int32 Index = Map ? Map->Grid.FromId(Cell) : INDEX_NONE;
	if (Index == INDEX_NONE)
	{
		return false;
	}
	const FTerragenWalkCell Walk = Map->Get(Index);
	bWalkable = Walk.IsWalkable();
	Flags = Walk.Flags;
	Cost = Walk.Cost;
	Region = Walk.Region;
	return true;
}

TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> ATerragenPlanet::AcquireWalkMap() const
{
	const FTerragenPlanetState* S = IsInGameThread() ? GetState() : State.Get();
	if (!S)
	{
		return nullptr;
	}
	FScopeLock Lock(&S->WalkLock);
	return S->Walk;
}

// ---------------------------------------------------------------- Vegetation

TArray<int32> ATerragenPlanet::ClearVegetation(const FTerragenFootprint& Footprint)
{
	TArray<int32> Ids;
	if (FTerragenPlanetState* S = GetState())
	{
		const FTerragenClearedSite Site = S->MakeSite(Footprint);
		TArray<int32> All;
		S->ItemsOn(Site, All);
		for (const int32 Id : All)
		{
			if (!S->Removed.Contains(Id))
			{
				Ids.Add(Id);
			}
		}
		S->Cleared.Add(Site);
		S->SetRemoved(Ids, true);
		S->RefreshCover(Site);
	}
	return Ids;
}

void ATerragenPlanet::RemoveVegetation(const TArray<int32>& Ids)
{
	if (FTerragenPlanetState* S = GetState())
	{
		S->SetRemoved(Ids, true);
	}
}

void ATerragenPlanet::RestoreVegetation(const TArray<int32>& Ids)
{
	if (FTerragenPlanetState* S = GetState())
	{
		S->SetRemoved(Ids, false);
	}
}

void ATerragenPlanet::RestoreArea(const FTerragenFootprint& Footprint)
{
	if (FTerragenPlanetState* S = GetState())
	{
		const FTerragenClearedSite Site = S->MakeSite(Footprint);
		for (int32 I = S->Cleared.Num() - 1; I >= 0; --I)
		{
			if (S->Cleared[I].Overlaps(Site))
			{
				const FTerragenClearedSite Old = S->Cleared[I];
				S->Cleared.RemoveAt(I);
				TArray<int32> Ids;
				S->ItemsOn(Old, Ids);
				S->SetRemoved(Ids, false);
				S->RefreshCover(Old);
			}
		}
	}
}

TArray<uint8> ATerragenPlanet::GetVegetationState() const
{
	TArray<uint8> Bytes;
	if (const FTerragenPlanetState* S = GetState())
	{
		FMemoryWriter Ar(Bytes);
		int32 Version = 1;
		FString Hash = Planet->ContentHash;
		TArray<int32> Ids = S->Removed.Array();
		Ids.Sort();
		TArray<FTerragenClearedSite> Sites = S->Cleared;
		Ar << Version << Hash << Ids << Sites;
	}
	return Bytes;
}

bool ATerragenPlanet::SetVegetationState(const TArray<uint8>& Bytes)
{
	FTerragenPlanetState* S = GetState();
	if (!S || Bytes.IsEmpty())
	{
		return false;
	}
	FMemoryReader Ar(Bytes);
	int32 Version = 0;
	FString Hash;
	TArray<int32> Ids;
	TArray<FTerragenClearedSite> Sites;
	Ar << Version;
	if (Version != 1)
	{
		return false;
	}
	Ar << Hash << Ids << Sites;
	if (Ar.IsError() || Hash != Planet->ContentHash)
	{
		return false;
	}
	const TSet<int32> Wanted(Ids);
	TArray<int32> Restore;
	for (const int32 Id : S->Removed)
	{
		if (!Wanted.Contains(Id))
		{
			Restore.Add(Id);
		}
	}
	const TArray<FTerragenClearedSite> OldSites = S->Cleared;
	S->Cleared = Sites;
	S->SetRemoved(Restore, false);
	S->SetRemoved(Ids, true);
	for (const FTerragenClearedSite& Site : OldSites)
	{
		S->RefreshCover(Site);
	}
	for (const FTerragenClearedSite& Site : Sites)
	{
		S->RefreshCover(Site);
	}
	return true;
}

int32 ATerragenPlanet::VegetationFromHit(const UPrimitiveComponent* Component, int32 HitItem) const
{
	const TPair<int32, int32>* Found = State && Component ? State->ComponentGroups.Find(Component) : nullptr;
	if (!Found || !State->Leaves[Found->Key].Plants.IsValidIndex(Found->Value))
	{
		return INDEX_NONE;
	}
	// Removed items are not in the component, so count past them
	const TArray<int32>& Ids = State->Leaves[Found->Key].Plants[Found->Value].Instances.Ids;
	for (const int32 Id : Ids)
	{
		if (!State->Removed.Contains(Id) && HitItem-- == 0)
		{
			return Id;
		}
	}
	return INDEX_NONE;
}

bool ATerragenPlanet::GetVegetationItem(int32 Id, FTransform& Transform, UStaticMesh*& Mesh, ETerragenLayer& Layer, bool& bRemoved) const
{
	const FTerragenPlanetState* S = GetState();
	if (!S || !S->Data->Items.IsValidIndex(Id) || !Planet->PlantTypes.IsValidIndex(S->Data->Items[Id].Type))
	{
		return false;
	}
	const FTerragenPlantType& Type = Planet->PlantTypes[S->Data->Items[Id].Type];
	Transform = S->Data->ItemTransform(Id, S->Data->TileOfItem(Id), Type) * FTransform(GetActorQuat(), GetActorLocation());
	Mesh = Type.Mesh;
	Layer = Type.Layer;
	bRemoved = S->Removed.Contains(Id);
	return true;
}

// ---------------------------------------------------------------- Streaming

void ATerragenPlanet::AddStreamingSource(AActor* Actor, float Radius)
{
	FTerragenPlanetState* S = GetState();
	if (S && Actor)
	{
		FTerragenPlanetState::FSource* Found = S->Sources.FindByPredicate([Actor](const auto& Source) { return Source.Actor == Actor; });
		FTerragenPlanetState::FSource& Source = Found ? *Found : S->Sources.AddDefaulted_GetRef();
		Source.Actor = Actor;
		Source.Radius = Radius;
		Source.bAdded = true;
	}
}

void ATerragenPlanet::RemoveStreamingSource(AActor* Actor)
{
	if (FTerragenPlanetState* S = GetState())
	{
		S->Sources.RemoveAll([Actor](const auto& Source) { return Source.Actor == Actor; });
	}
}

bool ATerragenPlanet::IsReady(const FVector& Location, float Radius) const
{
	const FTerragenPlanetState* S = GetState();
	return S && S->IsSolid(S->ToLocal(Location), Radius);
}

void ATerragenPlanet::LoadAreaNow(const FVector& Location, float Radius)
{
	if (FTerragenPlanetState* S = GetState())
	{
		S->LoadSolidNow(S->ToLocal(Location), Radius);
	}
}

FString ATerragenPlanet::GetStatusText() const
{
	if (!State)
	{
		return TEXT("No planet");
	}
	int32 Loaded = 0, Visible = 0, Solid = 0, Groups = 0;
	int64 Plants = 0;
	for (const auto& Tile : State->Tiles)
	{
		Loaded += Tile.Load == ETerragenLoad::Ready;
		Visible += Tile.bShown;
	}
	for (const auto& Leaf : State->Leaves)
	{
		Solid += Leaf.Solid != nullptr;
		for (const auto& Group : Leaf.Plants)
		{
			Groups += Group.Component != nullptr;
			Plants += Group.Component ? Group.Instances.Transforms.Num() : 0;
		}
	}
	return FString::Printf(TEXT("Tiles %d shown, %d loaded, %d solid. Vegetation %lld in %d groups. Grass patches %d. Jobs %d."), Visible, Loaded, Solid, Plants, Groups, State->Cover.Num(), State->InFlight);
}

// ---------------------------------------------------------------- Subsystem

ATerragenPlanet* UTerragenSubsystem::FindPlanetAt(const UObject* WorldContext, const FVector& Location)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	const UTerragenSubsystem* Subsystem = World ? World->GetSubsystem<UTerragenSubsystem>() : nullptr;
	ATerragenPlanet* Best = nullptr;
	double BestDistance = MAX_dbl;
	if (Subsystem)
	{
		for (const TWeakObjectPtr<ATerragenPlanet>& Planet : Subsystem->Planets)
		{
			if (Planet.IsValid() && Planet->HasPlanet())
			{
				const double Distance = FMath::Abs(FVector::Dist(Location, Planet->GetActorLocation()) - Planet->GetSeaLevelRadius());
				if (Distance < BestDistance)
				{
					BestDistance = Distance;
					Best = Planet.Get();
				}
			}
		}
	}
	return Best;
}

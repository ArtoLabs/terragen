#pragma once

#include "Containers/MpscQueue.h"
#include "TerragenPlanet.h"
#include "TerragenTile.h"

class UInstancedStaticMeshComponent;

/** A cleared building site, relative to the planet. */
struct FTerragenClearedSite
{
	FVector Center = FVector::ZeroVector;
	FVector AxisX = FVector::ForwardVector;
	FVector AxisY = FVector::RightVector;
	FVector2D Half = FVector2D::ZeroVector;

	bool Contains(const FVector& Point, double Margin = 0) const
	{
		const FVector D = Point - Center;
		return FMath::Abs(D | AxisX) <= Half.X + Margin && FMath::Abs(D | AxisY) <= Half.Y + Margin && (Point | Center) > 0;
	}
	bool Overlaps(const FTerragenClearedSite& Other) const;
	friend FArchive& operator<<(FArchive& Ar, FTerragenClearedSite& S) { return Ar << S.Center << S.AxisX << S.AxisY << S.Half; }
};

/** Copies of one mesh, ready to show. */
struct FTerragenInstances
{
	int32 Type = 0;
	TArray<FTransform> Transforms;
	/** Item IDs in the same order. Empty for ground cover. */
	TArray<int32> Ids;
};

enum class ETerragenLoad : uint8
{
	None,
	Loading,
	Ready
};

/** Everything a planet actor keeps while it is showing a planet. */
struct FTerragenPlanetState
{
	using FDataPtr = TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe>;

	struct FTile
	{
		FVector Center;
		double Radius = 0;
		float Top = 0;
		double AngularRadius = 0;
		ETerragenLoad Load = ETerragenLoad::None;
		bool bShown = false;
		bool bWanted = false;
		/** Finer tiles stand in for it */
		bool bSplit = false;
		double LastUsed = 0;
		UTerragenTileComponent* Ground = nullptr;
		UTerragenTileComponent* Water = nullptr;
	};

	struct FPlantGroup
	{
		FTerragenInstances Instances;
		UInstancedStaticMeshComponent* Component = nullptr;
		bool bSolid = false;
	};

	struct FLeaf
	{
		ETerragenLoad SolidLoad = ETerragenLoad::None;
		UTerragenCollisionComponent* Solid = nullptr;
		double LastSolid = 0;
		/** Someone was within a few metres */
		double LastClose = 0;
		ETerragenLoad PlantLoad = ETerragenLoad::None;
		/** It is in NearPlants */
		bool bListed = false;
		TArray<FPlantGroup> Plants;
	};

	struct FCoverPatch
	{
		ETerragenLoad Load = ETerragenLoad::None;
		uint32 Order = 0;
		TArray<UInstancedStaticMeshComponent*> Components;
	};

	struct FSource
	{
		TWeakObjectPtr<AActor> Actor;
		/** cm. 0 follows the planet's setting. */
		float Radius = 0;
		bool bAdded = false;
		bool bReady = false;
	};

	struct FFinished
	{
		int32 Tile = INDEX_NONE;
		TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> Ground, Water;
		FTerragenTileShape Shape;
		TArray<FTerragenInstances> Plants;
		enum
		{
			Show,
			Solid,
			Plant,
			Cover
		} Kind = Show;
		uint32 Order = 0;
	};

	ATerragenPlanet& Owner;
	FDataPtr Data;
	TWeakObjectPtr<UTerragenPlanetAsset> Asset;
	TSharedRef<TMpscQueue<FFinished>, ESPMode::ThreadSafe> Finished = MakeShared<TMpscQueue<FFinished>, ESPMode::ThreadSafe>();
	int32 InFlight = 0;
	bool bCanDraw = true;

	TArray<FTile> Tiles;
	TArray<FLeaf> Leaves;
	TMap<int32, FCoverPatch> Cover;
	uint32 CoverOrder = 0;
	TArray<FSource> Sources;
	float FarthestPlant = 0;
	float TallestPlant = 0;

	TSet<int32> Removed;
	TArray<FTerragenClearedSite> Cleared;
	TMap<TObjectKey<UPrimitiveComponent>, TPair<int32, int32>> ComponentGroups;

	mutable FCriticalSection WalkLock;
	TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> Walk;

	FTerragenPlanetState(ATerragenPlanet& InOwner, UTerragenPlanetAsset& InAsset);
	~FTerragenPlanetState();

	void Update();
	FVector ToLocal(const FVector& World) const;
	FVector ToWorld(const FVector& Local) const;
	int32 LeafStart() const { return FTerragenGrid::LevelStart(Data->Grid.LeafLevel); }
	void LeavesNear(const FVector& Local, double Distance, TArray<int32>& Out) const;
	bool IsSolid(const FVector& Local, double Distance) const;
	void LoadSolidNow(const FVector& Local, double Distance);
	FTerragenClearedSite MakeSite(const FTerragenFootprint& Footprint) const;
	/** Items standing on a site, removed ones included. */
	void ItemsOn(const FTerragenClearedSite& Site, TArray<int32>& Out) const;
	void SetRemoved(const TArray<int32>& Ids, bool bRemoved);
	void RefreshCover(const FTerragenClearedSite& Site);

private:
	TArray<FVector> Views;
	TArray<int32> Shown, ShowNext;
	/** Leaves whose plants matter now: close to a view or to someone, or still loaded */
	TArray<int32> NearPlants;
	/** Leaves that someone needs to be solid in this frame */
	TArray<int32> SolidNow;
	/** Counts frames, to take turns in checking distant tiles */
	uint32 Frame = 0;
	struct FRequest
	{
		double Priority;
		int32 Tile;
		decltype(FFinished::Kind) Kind;
	};
	TArray<FRequest> Requests;
	double Now = 0;
	double Budget = 0;

	void GatherViews();
	void TakeFinished();
	void UpdateTiles();
	bool Visit(int32 Tile, int32 Level, int32 Face, int32 X, int32 Y);
	bool ShowLoadedChildren(int32 Level, int32 Face, int32 X, int32 Y);
	/** Ahead: how many cm further than the horizon to look. Below 0, less far. */
	bool IsBeyondHorizon(const FTile& Tile, double ExtraHeight = 0, double Ahead = 0) const;
	double ViewDistance(const FTile& Tile) const;
	void UpdateSolid();
	void UpdatePlants();
	void UpdateCover();
	void StartRequests();
	void Start(int32 Tile, decltype(FFinished::Kind) Kind, uint32 Order = 0);
	void ShowTile(int32 Tile, bool bShow);
	void DropTile(FTile& Tile);
	void MakeSolid(int32 Leaf, const FTerragenTileShape& Shape);
	UInstancedStaticMeshComponent* MakeInstances(const FTerragenPlantType& Type, const TArray<FTransform>& Transforms, bool bSolid);
	void FillPlants(FPlantGroup& Group);
	void DropPlants(FLeaf& Leaf);
	void DropCover(FCoverPatch& Patch);
	bool OverBudget() const;
};

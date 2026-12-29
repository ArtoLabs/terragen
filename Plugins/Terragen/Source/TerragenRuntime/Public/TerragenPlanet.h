#pragma once

#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/PimplPtr.h"
#include "TerragenTypes.h"
#include "TerragenPlanet.generated.h"

class ATerragenPlanet;
class FTerragenPlanetData;
class FTerragenWalkMap;
class UTerragenPlanetAsset;
struct FTerragenPlanetState;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FTerragenAreaReady, AActor*, Source);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FTerragenWalkMapChanged, const TArray<FTerragenCellId>&, Cells);

/**
 * A planet in a level. Place it, choose a planet asset, and it loads and shows itself around the camera.
 * It may be moved and turned in the editor, but not scaled, and it stays still while the game runs.
 *
 * All positions here are ordinary world positions in cm. Functions are for the game thread unless they say otherwise.
 */
UCLASS(hidecategories = (Input, Collision, HLOD, Physics, Networking, Replication, Cooking, LevelInstance, DataLayers))
class TERRAGENRUNTIME_API ATerragenPlanet : public AActor
{
	GENERATED_BODY()

public:
	ATerragenPlanet();
	virtual ~ATerragenPlanet() override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Terragen")
	TObjectPtr<UTerragenPlanetAsset> Planet;

	/** Higher keeps fine detail further from the camera. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "0.3", ClampMax = "4"))
	float DetailDistance = 1;
	/** Multiplies how far away trees, rocks and bushes are drawn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "0.1", ClampMax = "4"))
	float VegetationDistance = 1;
	/** How far from the camera grass is drawn, in metres. 0 turns it off. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "0", ClampMax = "150", ForceUnits = "m"))
	float GroundCoverDistance = 35;
	/** Plants further from the camera than this stand still, which is cheaper than swaying in the wind. In metres. 0 lets them all sway. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "0", ClampMax = "1000", ForceUnits = "m"))
	float WindDistance = 40;
	/** Solid ground is kept ready this far around each player, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Performance", meta = (ClampMin = "10", ClampMax = "500", ForceUnits = "m"))
	float CollisionDistance = 40;

	// ------------------------------------------------------------ Asking about a place

	/** False until a planet asset is chosen and loaded. */
	UFUNCTION(BlueprintPure, Category = "Terragen")
	bool HasPlanet() const;
	/** Distance from the centre to sea level, in cm. */
	UFUNCTION(BlueprintPure, Category = "Terragen")
	double GetSeaLevelRadius() const;
	UFUNCTION(BlueprintPure, Category = "Terragen")
	FVector GetUpVector(const FVector& Location) const;
	/** Everything about the ground above or below a location. Works anywhere on the planet, loaded or not. */
	UFUNCTION(BlueprintCallable, Category = "Terragen")
	FTerragenSurfaceSample SampleSurface(const FVector& Location) const;
	/** Flat axes standing on the ground: X along the heading, Z up. Useful for laying out buildings and streets. */
	UFUNCTION(BlueprintCallable, Category = "Terragen")
	FTransform MakeLocalFrame(const FVector& Location, const FVector& Heading) const;
	/** Measures a building site. */
	UFUNCTION(BlueprintCallable, Category = "Terragen")
	FTerragenSiteReport SampleFootprint(const FTerragenFootprint& Footprint) const;
	UFUNCTION(BlueprintCallable, Category = "Terragen")
	FTerragenRiverNetwork GetRiverNetwork() const;

	/** The baked land, for reading from any thread. Positions in it are relative to this actor. */
	TSharedPtr<const FTerragenPlanetData, ESPMode::ThreadSafe> GetData() const;

	// ------------------------------------------------------------ Walking map

	UFUNCTION(BlueprintPure, Category = "Terragen|Walking")
	FTerragenCellId CellAt(const FVector& Location) const;
	/** Middle of a cell, on the ground. */
	UFUNCTION(BlueprintPure, Category = "Terragen|Walking")
	FVector CellCenter(FTerragenCellId Cell) const;
	/** The eight cells around a cell, or seven at a few special places. */
	UFUNCTION(BlueprintPure, Category = "Terragen|Walking")
	TArray<FTerragenCellId> GetNeighbours(FTerragenCellId Cell) const;
	UFUNCTION(BlueprintPure, Category = "Terragen|Walking")
	bool GetCell(FTerragenCellId Cell, bool& bWalkable, UPARAM(meta = (Bitmask, BitmaskEnum = "/Script/TerragenRuntime.ETerragenWalkFlags")) int32& Flags, int32& Cost, int32& Region) const;
	/** The walking map as it is now, for searching on any thread. Later changes make a new map and leave this one alone. Safe to call from any thread. */
	TSharedPtr<const FTerragenWalkMap, ESPMode::ThreadSafe> AcquireWalkMap() const;
	UPROPERTY(BlueprintAssignable, Category = "Terragen|Walking")
	FTerragenWalkMapChanged OnWalkMapChanged;

	// ------------------------------------------------------------ Vegetation

	/** Removes trees, rocks, bushes and grass from a site. Returns the IDs of the items removed. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	TArray<int32> ClearVegetation(const FTerragenFootprint& Footprint);
	/** Removes single items, such as one felled tree. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	void RemoveVegetation(const TArray<int32>& Ids);
	/** Puts back removed items. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	void RestoreVegetation(const TArray<int32>& Ids);
	/** Puts back everything on cleared sites that overlap this one, grass included. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	void RestoreArea(const FTerragenFootprint& Footprint);
	/** What has been cleared, for the game's save file. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	TArray<uint8> GetVegetationState() const;
	/** False if the state was saved with a different planet. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	bool SetVegetationState(const TArray<uint8>& State);
	/** The item a line trace hit, or -1. Pass the trace's Component and Item. */
	UFUNCTION(BlueprintPure, Category = "Terragen|Vegetation")
	int32 VegetationFromHit(const UPrimitiveComponent* Component, int32 HitItem) const;
	/** Where an item stands. False if the ID is wrong. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Vegetation")
	bool GetVegetationItem(int32 Id, FTransform& Transform, UStaticMesh*& Mesh, ETerragenLayer& Layer, bool& bRemoved) const;

	// ------------------------------------------------------------ Streaming

	/** Keeps solid ground ready around an actor. Players are included already. Radius in cm; 0 uses CollisionDistance. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Streaming")
	void AddStreamingSource(AActor* Actor, float Radius = 0);
	UFUNCTION(BlueprintCallable, Category = "Terragen|Streaming")
	void RemoveStreamingSource(AActor* Actor);
	/** True if the ground here is solid and safe to stand on. Radius in cm. */
	UFUNCTION(BlueprintPure, Category = "Terragen|Streaming")
	bool IsReady(const FVector& Location, float Radius = 100) const;
	/** Makes the ground here solid before returning. Causes a short pause; use it while loading or before a teleport. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Streaming")
	void LoadAreaNow(const FVector& Location, float Radius = 100);
	/** Called when the ground around a streaming source becomes solid. */
	UPROPERTY(BlueprintAssignable, Category = "Terragen|Streaming")
	FTerragenAreaReady OnAreaReady;

	/** Tiles, vegetation groups and so on, for tuning. */
	UFUNCTION(BlueprintCallable, Category = "Terragen|Streaming")
	FString GetStatusText() const;
	/** Milliseconds of the game thread that Terragen used in the last frame, for tuning. */
	UFUNCTION(BlueprintPure, Category = "Terragen|Streaming")
	float GetUpdateTime() const { return UpdateTime; }

	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override { return true; }
	virtual void PostRegisterAllComponents() override;
	virtual void PostUnregisterAllComponents() override;
	virtual void BeginPlay() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual bool GetReferencedContentObjects(TArray<UObject*>& Objects) const override;
#endif

private:
	friend FTerragenPlanetState;
	TPimplPtr<FTerragenPlanetState> State;
	float UpdateTime = 0;

	/** Follows the planet asset, starting afresh when it changes. */
	bool EnsureState();
	FTerragenPlanetState* GetState() const;
};

/** Finds the planets in a world. */
UCLASS()
class TERRAGENRUNTIME_API UTerragenSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** The planet whose surface is nearest, or null if there is none. */
	UFUNCTION(BlueprintPure, Category = "Terragen", meta = (WorldContext = "WorldContext"))
	static ATerragenPlanet* FindPlanetAt(const UObject* WorldContext, const FVector& Location);

	TArray<TWeakObjectPtr<ATerragenPlanet>> Planets;
};

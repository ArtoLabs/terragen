#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Tasks/Task.h"
#include "TerragenPathfinder.h"
#include "TerragenTrials.generated.h"

class ATerragenPlanet;
class ATerragenWalker;

/**
 * Long automatic trials of walking and navigation, started from the command line of a running level.
 *
 *   -TerragenTrial=Round            People walk right around the planet along different great circles.
 *     -Walkers=8
 *   -TerragenTrial=Crowd            People keep walking to random places while blocks are dropped in their way.
 *     -Npcs=50 -Agents=450 -Minutes=10 -Journey=800     Npcs are solid characters. Agents are positions only, moved over the sampled ground.
 *                                      Journey is the farthest that anyone goes, in metres.
 *
 * Add -nullrhi -benchmark -fps=30 to run faster than real time. The exit code is 0 if the trial passed.
 */
UCLASS()
class UTerragenTrials : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Tick(float DeltaSeconds) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UTerragenTrials, STATGROUP_Tickables); }

private:
	using FBlocked = FTerragenPathfinder::FBlocked;
	using FResult = FTerragenPathfinder::FResult;

	struct FRoundWalker
	{
		TWeakObjectPtr<ATerragenWalker> Body;
		FString Name;
		FVector Pole;
		FVector Start;
		FVector Last;
		double Turned = 0;
		double Marked = 0;
		double MarkedAt = 0;
		int32 Snags = 0;
		double Finished = 0;
	};

	struct FPerson
	{
		TWeakObjectPtr<ATerragenWalker> Body;
		/** Where they are, from the planet's centre */
		FVector Dir = FVector::UpVector;
		float Speed = 200;
		TArray<int32> Path;
		int32 Next = 0;
		int32 Goal = INDEX_NONE;
		double RestUntil = 0;
		UE::Tasks::TTask<FResult> Search;
		uint32 SearchedBlocks = 0;
		double SearchBegan = 0;
		FVector Mark = FVector::ZeroVector;
		double MarkedAt = 0;
		int32 Trips = 0;
		double Walked = 0;
	};

	struct FBlock
	{
		TWeakObjectPtr<AActor> Actor;
		TArray<int32> Cells;
		double Until = 0;
	};

	FString Trial;
	double Time = 0;
	double Began = 0;
	int32 Frames = 0;
	FRandomStream Random = FRandomStream(5);

	TArray<FRoundWalker> Walkers;

	TArray<FPerson> People;
	TArray<FBlock> Blocks;
	TSharedPtr<const FBlocked, ESPMode::ThreadSafe> Blocked = MakeShared<FBlocked, ESPMode::ThreadSafe>();
	uint32 BlockVersion = 0;
	double Journey = 800;
	double NextBlock = 20;
	double NextNews = 0;
	int32 BlocksDropped = 0, Rerouted = 0, Stuck = 0, NoWay = 0, InsideBlock = 0, Trespasses = 0;
	TArray<float> SearchTimes;
	TArray<float> SearchLengths;
	double AgentSeconds = 0, FollowSeconds = 0;
	float WorstSunk = 0;

	void StartRound(ATerragenPlanet& Planet);
	void TickRound(ATerragenPlanet& Planet);
	void StartCrowd(ATerragenPlanet& Planet);
	void TickCrowd(ATerragenPlanet& Planet, float DeltaSeconds);
	void ChooseGoal(ATerragenPlanet& Planet, FPerson& Person);
	void Seek(ATerragenPlanet& Planet, FPerson& Person);
	void DropBlock(ATerragenPlanet& Planet);
	void LiftBlocks();
	void Finish(bool bPassed);
	ATerragenWalker* SpawnWalker(ATerragenPlanet& Planet, const FVector& Dir, float Speed);
};

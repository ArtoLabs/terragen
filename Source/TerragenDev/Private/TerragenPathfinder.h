#pragma once

#include "TerragenPlanetData.h"

/**
 * A plain A* search over Terragen's walking map, to prove that the map is good enough to navigate with.
 * The game's own navigation plugin will replace it. Safe to use from several threads at once.
 */
struct FTerragenPathfinder
{
	/** Cells blocked by the game, such as buildings */
	using FBlocked = TSet<int32>;

	struct FResult
	{
		bool bFound = false;
		TArray<int32> Cells;
		/** Metres */
		float Length = 0;
		int32 Looked = 0;
		double Milliseconds = 0;
	};

	static bool CanStand(const FTerragenWalkMap& Map, const FBlocked& Blocked, int32 Cell) { return Map.IsWalkable(Cell) && !Blocked.Contains(Cell); }
	static FResult Find(const FTerragenWalkMap& Map, const FBlocked& Blocked, int32 From, int32 To);
	/** True if someone can walk from one cell to another in a straight line. */
	static bool IsStraightClear(const FTerragenWalkMap& Map, const FBlocked& Blocked, const FVector& FromDir, const FVector& ToDir);
};

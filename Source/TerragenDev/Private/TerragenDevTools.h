#pragma once

#if WITH_EDITOR

#include "TerragenGenerator.h"

namespace TerragenDev
{
	/** Two biomes and three plants with no meshes, enough to test the generator alone. */
	FTerragenGeneratorInput StandInInput(int32 Seed = 1, float Radius = 250);
	/** Draws the whole planet as a flat map: Name_land.png and Name_walk.png. */
	void DrawMaps(const FTerragenPlanetData& Data, const FTerragenGeneratorInput& Input, const FString& PathAndName);
	/** Rebuilds the plugin's Content folder from generated pictures and meshes. */
	bool BuildContent(const FString& Source, const FString& Tools);
	/** Puts a planet in a new level with a sun and sky. */
	bool MakeTestMap(const FString& PlanetPath, const FString& MapPath);
}

#endif

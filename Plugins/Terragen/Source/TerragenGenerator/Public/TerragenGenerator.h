#pragma once

#include "TerragenPlanetData.h"
#include "TerragenPlanetSettings.h"
#include "Math/Interval.h"

/** What the generator needs to know about a biome. */
struct FTerragenGeneratorBiome
{
	FString Name;
	float Share = 1;
	FFloatInterval Temperature = FFloatInterval(0, 1);
	FFloatInterval Moisture = FFloatInterval(0, 1);
	float WalkingEffort = 1;
	/** Texture array slices for ground, cliff and shore. */
	uint8 Slices[3] = {0, 0, 0};
};

/** Rules for scattering one mesh. In the same order as the planet asset's PlantTypes. */
struct FTerragenGeneratorPlant
{
	FTerragenPlantType Type;
	/** Items per square metre where conditions suit it. */
	float Density = 0;
	/** Metres */
	float Spacing = 1;
	/** Degrees */
	FFloatInterval Slope = FFloatInterval(0, 90);
	/** Metres above sea level */
	FFloatInterval Altitude = FFloatInterval(-10000, 10000);
	/** Metres from water */
	FFloatInterval ShoreDistance = FFloatInterval(0, 100000);
	float Clumping = 0;
};

struct FTerragenGeneratorInput
{
	FTerragenPlanetSettings Settings;
	TArray<FTerragenGeneratorBiome> Biomes;
	TArray<FTerragenGeneratorPlant> Plants;
};

struct FTerragenGeneratorResult
{
	/** Null if generation failed or was cancelled. */
	TSharedPtr<FTerragenPlanetData, ESPMode::ThreadSafe> Data;
	bool bCancelled = false;
	/** Problems that make the planet unusable. */
	TArray<FString> Errors;
	/** Things worth knowing that do not stop the planet working. */
	TArray<FString> Warnings;
	/** Sizes, shares and timings, one fact per line. */
	TArray<FString> Facts;

	// Measured results, for tests
	float SeaShare = 0;
	TArray<float> BiomeShares;
	/** Share of dry land in the largest region people can walk around in. */
	float LargestRegionShare = 0;
	double Seconds = 0;
};

/** Called with progress from 0 to 1 and the name of the stage. Return false to cancel. Runs on the calling thread. */
using FTerragenProgress = TFunctionRef<bool(float Done, const TCHAR* Stage)>;

namespace TerragenGenerator
{
	/** Makes a planet. The same input always gives the same planet. Can run on any thread. */
	TERRAGENGENERATOR_API FTerragenGeneratorResult Run(const FTerragenGeneratorInput& Input, FTerragenProgress Progress);

	/** The checks that run after every generation. Adds to Errors and Warnings. */
	TERRAGENGENERATOR_API void Validate(const FTerragenPlanetData& Data, const FTerragenGeneratorInput& Input, FTerragenGeneratorResult& Result);
}

#pragma once

#include "TerragenGenerator.h"
#include "TerragenSurfaceBaker.h"
#include "UObject/StrongObjectPtr.h"

class ATerragenPlanet;
class UTerragenBiome;
class UTerragenPlanetAsset;
class UTerragenPlanetPreset;
class UWorld;

/** Makes a planet from settings to saved asset. Call the three steps in order; only Generate may run on another thread. */
class TERRAGENEDITOR_API FTerragenBuilder
{
public:
	/** Whether a planet can be saved under this name. If not, says why. */
	static bool CanSaveAs(const FString& Name, FString& Problem);
	/** Scans biome folders and loads what they use. False if the planet cannot be made; see Report. */
	bool Prepare(const FTerragenPlanetSettings& Settings);
	void Generate(FTerragenProgress Progress);
	/** Bakes textures and saves the planet under this name. Null if generation failed or was cancelled. */
	UTerragenPlanetAsset* Finish(const FString& Name);

	/** All three steps at once. */
	static UTerragenPlanetAsset* Build(const FTerragenPlanetSettings& Settings, const FString& Name, FTerragenProgress Progress, FString& OutReport);
	/** Shows a planet in a level. A new one is turned so that a flat, dry place lies at the level's origin. */
	static ATerragenPlanet* Place(UTerragenPlanetAsset* Planet, UWorld* World);
	/**
	 * Makes sure that Play puts people on this planet's ground. Without a Player Start, Unreal puts them waist-deep in it, and they fall through.
	 * Adds one if the level has none, and moves its own if the land has changed under it. The report says so.
	 */
	void SetPlayerStart(const ATerragenPlanet& Planet);
	/** Lifts the editor's cameras out of the ground. In an empty level they start at the origin, which is where Place puts the ground. */
	static void RaiseCameras(const ATerragenPlanet& Planet);
	/** Adds Unreal's own sun, sky, sky light and a fixed exposure, set up for a planet this small. Does nothing and returns false if the level already has a sun. */
	static bool AddSunAndSky(const ATerragenPlanet& Planet);
	/** Advice for a project that uses these on a card with this much memory. Empty if there is nothing to say. */
	static FString AboutSettings(double CardGigabytes, bool bLumen, bool bVirtualShadows);
	/** Keeps settings as an asset, replacing a preset of the same name. Returns null and says why if it cannot. */
	static UTerragenPlanetPreset* SavePreset(const FTerragenPlanetSettings& Settings, const FString& PackageName, FString& Problem);
	/** The biomes these settings would use. */
	static TArray<UTerragenBiome*> GetBiomes(const FTerragenPlanetSettings& Settings, TArray<float>& Shares, TArray<FString>& Notes);

	const FTerragenGeneratorResult& GetResult() const { return Result; }
	FString GetReport() const;

private:
	FTerragenGeneratorInput Input;
	FTerragenGeneratorResult Result;
	FTerragenSurfaceBaker Baker;
	TArray<TStrongObjectPtr<UTerragenBiome>> Biomes;
	TArray<TStrongObjectPtr<UObject>> Meshes;
	TArray<FTerragenPlantType> GroundCover;
	TArray<FString> Notes;
	TArray<FString> Problems;
	TArray<FString> Warnings;
	TArray<FString> Facts;

	void AddScatter(const UTerragenBiome& Biome, const UTerragenBiome& Source, int32 Index);
	/** Names files that plants, rocks and ground need but the project lacks. Common with assets copied from elsewhere. */
	void CheckFiles();
	/** Makes sure every mesh's materials may be drawn many times over. Without this setting, a finished game shows them in plain grey. */
	void CheckMaterials();
	/** Reports what the meshes cost to draw. */
	void CheckMeshes();
};

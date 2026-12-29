#pragma once

#include "TerragenTypes.h"

class UTerragenBiome;
class UTexture;

/** Turns folders of assets into biomes. */
namespace TerragenBiomeFolders
{
	/** Every biome folder in the project, by name. */
	TERRAGENEDITOR_API TArray<FString> Find();
	/** The biome made from a folder, or null if it has not been scanned yet. */
	TERRAGENEDITOR_API UTerragenBiome* Get(const FString& Folder);
	/** Makes a folder with subfolders to sort assets into, and its biome. Returns null and says why if it cannot. */
	TERRAGENEDITOR_API UTerragenBiome* Create(const FString& Name, FText& Problem);
	/**
	 * Makes or updates the biome of a folder. New assets are sorted and added, deleted ones are dropped, and values set by hand stay.
	 * Notes explain anything the user may want to know.
	 */
	TERRAGENEDITOR_API UTerragenBiome* Scan(const FString& Folder, TArray<FString>& Notes);
	/** The built-in biome that best stands in for one with this name. */
	TERRAGENEDITOR_API UTerragenBiome* BestBuiltIn(const FString& Name);
	/** Every texture a mesh's materials use. */
	TERRAGENEDITOR_API TArray<const UTexture*> TexturesOf(const UStaticMesh& Mesh);
	/** Triangles one plant or rock may have close up before Terragen looks for a lighter detail level. */
	TERRAGENEDITOR_API int32 TriangleLimit(ETerragenLayer Layer);
	/** Whether an asset's file is there, or the asset is new and has no file yet. */
	TERRAGENEDITOR_API bool IsThere(const FString& Package);
	/** Whether it can be read as well. Damaged files and files saved by a newer engine are there, but cannot be. */
	TERRAGENEDITOR_API bool Loads(const FString& Package);
	/** Saves an asset's file without asking. */
	TERRAGENEDITOR_API bool Save(UObject* Asset);
}

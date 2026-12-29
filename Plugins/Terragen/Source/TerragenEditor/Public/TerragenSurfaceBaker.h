#pragma once

#include "TerragenBiome.h"

class UTexture2DArray;

/**
 * Turns any mix of textures, materials and plain colours into two texture arrays, so the whole planet can be drawn with one material.
 * Colours hold base colour and height. Normals hold normal X and Y, roughness and occlusion.
 */
class TERRAGENEDITOR_API FTerragenSurfaceBaker
{
public:
	/** Returns the slice this surface will use. Identical surfaces share one. */
	uint8 Add(const FTerragenSurface& Surface, const FString& Name);
	int32 Num() const { return Surfaces.Num(); }
	TArray<float> GetTileSizes() const;
	/** Reads every source and fills both arrays. Notes lists anything that had to be made up. */
	void Bake(UTexture2DArray& Colors, UTexture2DArray& Normals, int32 Size, TArray<FString>& Notes) const;

private:
	struct FEntry
	{
		FTerragenSurface Surface;
		FString Name;
		FString Key;
	};
	TArray<FEntry> Surfaces;
};

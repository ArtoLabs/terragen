#include "TerragenEditorSettings.h"

#include "TerragenBiome.h"

UTerragenEditorSettings::UTerragenEditorSettings()
{
	BiomeFolder.Path = TEXT("/Game/Terragen/Biomes");
	PlanetFolder.Path = TEXT("/Game/Terragen/Planets");
	for (const TCHAR* Name : {TEXT("Meadow"), TEXT("BroadleafForest"), TEXT("PineHighlands")})
	{
		BuiltInBiomes.Add(TSoftObjectPtr<UTerragenBiome>(FSoftObjectPath(FString::Printf(TEXT("/Terragen/Biomes/%s.%s"), Name, Name))));
	}
	GroundMaterial = FSoftObjectPath(TEXT("/Terragen/Materials/M_TerragenGround.M_TerragenGround"));
	WaterMaterial = FSoftObjectPath(TEXT("/Terragen/Materials/M_TerragenWater.M_TerragenWater"));
}

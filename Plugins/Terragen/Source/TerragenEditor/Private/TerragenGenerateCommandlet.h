#pragma once

#include "Commandlets/Commandlet.h"
#include "TerragenGenerateCommandlet.generated.h"

/**
 * Makes a planet without opening the editor:
 *   UnrealEditor-Cmd Project.uproject -run=TerragenGenerate -Planet=MyPlanet
 * Options:
 *   -Preset=/Game/Path/MyPreset            Start from a saved preset
 *   -Settings="(Seed=4,Radius=300)"        Change single settings, written the way Unreal writes structs
 *   -Report=/file.txt                      Also write the report to a file
 * Biomes made from materials instead of textures need a graphics card: add -AllowCommandletRendering.
 */
UCLASS()
class UTerragenGenerateCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};

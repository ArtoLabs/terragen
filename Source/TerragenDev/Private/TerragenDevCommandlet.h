#pragma once

#include "Commandlets/Commandlet.h"
#include "TerragenDevCommandlet.generated.h"

/**
 * Developer tools that run without opening the editor.
 *   -run=TerragenDev -Action=Map -Seed=1 -Radius=250 -Out=/folder    Generates a planet from stand-in biomes and draws flat maps of it
 *   -run=TerragenDev -Action=Content -Source=/files -Tools=/repo/Tools   Rebuilds the plugin's content. Use Tools/build_content.sh
 *   -run=TerragenDev -Action=TestMap -Planet=/Game/X.X -Map=/Game/Y      Puts a planet in a new level with a sun and sky
 */
UCLASS()
class UTerragenDevCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};

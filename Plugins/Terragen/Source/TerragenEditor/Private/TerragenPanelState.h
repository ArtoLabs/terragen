#pragma once

#include "TerragenPlanetSettings.h"
#include "TerragenPanelState.generated.h"

/** What the Terragen panel shows, remembered between sessions. */
UCLASS(config = EditorPerProjectUserSettings)
class UTerragenPanelState : public UObject
{
	GENERATED_BODY()

public:
	/** Generating again with the same name updates that planet, wherever it is used. */
	UPROPERTY(EditAnywhere, config, Category = "Planet")
	FString Name = TEXT("MyPlanet");
	/** Choose a saved preset to load its settings. */
	UPROPERTY(EditAnywhere, Transient, Category = "Planet", meta = (DisplayThumbnail = "false"))
	TObjectPtr<UTerragenPlanetPreset> LoadPreset;
	/** Adds the planet to the open level, if it is not there yet. */
	UPROPERTY(EditAnywhere, config, Category = "Planet")
	bool bPlaceInLevel = true;
	UPROPERTY(EditAnywhere, config, Category = "Settings", meta = (ShowOnlyInnerProperties))
	FTerragenPlanetSettings Settings;

	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override
	{
		Super::PostEditChangeProperty(Event);
		if (LoadPreset)
		{
			Settings = LoadPreset->Settings;
			LoadPreset = nullptr;
		}
		SaveConfig();
	}
};

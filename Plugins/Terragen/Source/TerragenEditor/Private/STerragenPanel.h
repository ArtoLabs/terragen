#pragma once

#include "Async/Future.h"
#include "TerragenPanelState.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FTerragenBuilder;
class IDetailsView;
class SMultiLineEditableTextBox;
class SVerticalBox;

/** The Terragen window: biomes, settings, Generate and the report. */
class STerragenPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STerragenPanel) {}
	SLATE_END_ARGS()

	static const FName TabName;

	void Construct(const FArguments& Args);
	virtual ~STerragenPanel() override;

private:
	/** Shared with the thread that makes the land */
	struct FJob
	{
		std::atomic<float> Progress = 0;
		std::atomic<const TCHAR*> Stage = nullptr;
		std::atomic<bool> bCancel = false;
	};

	TStrongObjectPtr<UTerragenPanelState> State;
	TSharedPtr<SVerticalBox> BiomeList;
	TSharedPtr<SMultiLineEditableTextBox> Report;
	TSharedPtr<FTerragenBuilder> Builder;
	TSharedPtr<FJob> Job;
	TFuture<void> Work;
	FString NewBiomeName;

	bool IsBusy() const { return Job.IsValid(); }
	void ListBiomes();
	FReply NewBiome();
	FReply RescanAll();
	/** The name typed for the planet, as a file name */
	FString PlanetName() const;
	FReply Generate();
	FReply Cancel();
	FReply AddSky();
	FReply SavePreset();
	EActiveTimerReturnType Watch(double Now, float Delta);
	void Say(const FString& Text);
};

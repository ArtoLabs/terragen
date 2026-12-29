#include "TerragenGenerateCommandlet.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TerragenBuilder.h"
#include "TerragenPlanetSettings.h"

int32 UTerragenGenerateCommandlet::Main(const FString& Params)
{
	IAssetRegistry::GetChecked().SearchAllAssets(true);
	FString Name = TEXT("Planet"), Preset, Changes, ReportFile;
	FParse::Value(*Params, TEXT("Planet="), Name);
	FTerragenPlanetSettings Settings;
	if (FParse::Value(*Params, TEXT("Preset="), Preset))
	{
		const UTerragenPlanetPreset* Loaded = LoadObject<UTerragenPlanetPreset>(nullptr, *Preset);
		if (!Loaded)
		{
			UE_LOG(LogTerragen, Error, TEXT("There is no preset at %s"), *Preset);
			return 1;
		}
		Settings = Loaded->Settings;
	}
	if (FParse::Value(*Params, TEXT("Settings="), Changes, false)
		&& !FTerragenPlanetSettings::StaticStruct()->ImportText(*Changes, &Settings, nullptr, PPF_None, GLog, TEXT("Settings")))
	{
		UE_LOG(LogTerragen, Error, TEXT("Could not read the settings: %s"), *Changes);
		return 1;
	}

	const TCHAR* Shown = nullptr;
	FString Report;
	const UTerragenPlanetAsset* Planet = FTerragenBuilder::Build(Settings, Name, [&Shown](float, const TCHAR* Stage)
	{
		if (Stage != Shown)
		{
			Shown = Stage;
			UE_LOG(LogTerragen, Display, TEXT("%s"), Stage);
		}
		return true;
	}, Report);
	TArray<FString> Lines;
	Report.ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		UE_LOG(LogTerragen, Display, TEXT("| %s"), *Line);
	}
	if (FParse::Value(*Params, TEXT("Report="), ReportFile))
	{
		// Unreal moves to its own folder when it starts, so say where the command was given
		FFileHelper::SaveStringToFile(Report, *FPaths::ConvertRelativePathToFull(FPaths::LaunchDir(), ReportFile));
	}
	return Planet ? 0 : 1;
}

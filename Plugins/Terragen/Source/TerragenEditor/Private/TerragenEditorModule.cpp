#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "STerragenPanel.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "Terragen"

class FTerragenEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(STerragenPanel::TabName, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			return SNew(SDockTab).TabRole(NomadTab)[SNew(STerragenPanel)];
		}))
		.SetDisplayName(LOCTEXT("Title", "Terragen"))
		.SetTooltipText(LOCTEXT("Tip", "Make planets from your biome folders"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.World"))
		.SetMenuType(ETabSpawnerMenuType::Hidden);

		FTabManager::RegisterDefaultTabWindowSize(STerragenPanel::TabName, FVector2D(560, 900));

		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FTerragenEditorModule::AddMenus));
	}

	virtual void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(STerragenPanel::TabName);
		}
	}

private:
	void AddMenus()
	{
		const FToolMenuOwnerScoped Owner(this);
		const FUIAction Open(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(STerragenPanel::TabName); }));
		const FSlateIcon Icon(FAppStyle::GetAppStyleSetName(), "Icons.World");
		UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools")->FindOrAddSection("Terragen", LOCTEXT("Section", "Terragen"))
			.AddMenuEntry("OpenTerragen", LOCTEXT("Open", "Terragen Planet Builder"), LOCTEXT("OpenTip", "Make planets from your biome folders"), Icon, Open);
	}
};

IMPLEMENT_MODULE(FTerragenEditorModule, TerragenEditor)

#undef LOCTEXT_NAMESPACE

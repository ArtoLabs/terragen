#include "STerragenPanel.h"

#include "Async/Async.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IContentBrowserSingleton.h"
#include "IDetailsView.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TerragenBiome.h"
#include "TerragenBiomeFolders.h"
#include "TerragenBuilder.h"
#include "TerragenEditorSettings.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetAsset.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "Terragen"

const FName STerragenPanel::TabName = TEXT("Terragen");

namespace
{
	/** "3 trees, 1 rock, own ground" */
	FText Summary(const UTerragenBiome* Biome)
	{
		TArray<FString> Parts;
		int32 Counts[4] = {};
		for (const FTerragenScatter& S : Biome ? Biome->Scatter : TArray<FTerragenScatter>())
		{
			Counts[int32(S.Layer)] += S.bEnabled;
		}
		const auto Count = [&](ETerragenLayer Layer, const TCHAR* One, const TCHAR* Many)
		{
			if (const int32 N = Counts[int32(Layer)])
			{
				Parts.Add(FString::Printf(TEXT("%d %s"), N, N == 1 ? One : Many));
			}
		};
		Count(ETerragenLayer::Tall, TEXT("tree"), TEXT("trees"));
		Count(ETerragenLayer::WaistHigh, TEXT("bush"), TEXT("bushes"));
		Count(ETerragenLayer::Rock, TEXT("rock"), TEXT("rocks"));
		Count(ETerragenLayer::GroundCover, TEXT("ground plant"), TEXT("ground plants"));
		if (Biome && Biome->Ground.HasSource()) { Parts.Add(TEXT("own ground")); }
		if (Biome && Biome->Cliff.HasSource()) { Parts.Add(TEXT("own cliffs")); }
		if (Biome && Biome->Shore.HasSource()) { Parts.Add(TEXT("own shores")); }
		return Parts.IsEmpty() ? LOCTEXT("Empty", "Nothing in it yet, so built-in plants and ground are used") : FText::FromString(FString::Join(Parts, TEXT(", ")));
	}
}

void STerragenPanel::Construct(const FArguments& Args)
{
	State = TStrongObjectPtr<UTerragenPanelState>(NewObject<UTerragenPanelState>(GetTransientPackage(), NAME_None, RF_Transactional));
	FDetailsViewArgs DetailsArgs;
	DetailsArgs.bAllowSearch = false;
	DetailsArgs.bHideSelectionTip = true;
	DetailsArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	const TSharedRef<IDetailsView> Details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(DetailsArgs);
	Details->SetObject(State.Get());
	Details->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateLambda([this] { return !IsBusy(); }));

	const auto Heading = [](const FText& Text) { return SNew(STextBlock).Text(Text).Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle")); };
	ChildSlot
	[
		SNew(SSplitter).Orientation(Orient_Vertical)
		+ SSplitter::Slot().Value(0.72f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(8, 8, 8, 2)
			[
				Heading(LOCTEXT("Biomes", "Biomes"))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(8, 0)
			[
				SAssignNew(BiomeList, SVerticalBox)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(8, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(SEditableTextBox)
					.HintText(LOCTEXT("NewBiomeHint", "Name a new biome, such as Pine Mountains"))
					.OnTextChanged_Lambda([this](const FText& Text) { NewBiomeName = Text.ToString(); })
					.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Type) { Type == ETextCommit::OnEnter ? void(NewBiome()) : void(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
				[
					SNew(SButton).Text(LOCTEXT("NewBiome", "New Biome")).OnClicked(this, &STerragenPanel::NewBiome)
					.ToolTipText(LOCTEXT("NewBiomeTip", "Makes a folder for this biome. Put meshes, textures and materials in it, then generate."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
				[
					SNew(SButton).Text(LOCTEXT("Rescan", "Rescan Folders")).OnClicked(this, &STerragenPanel::RescanAll).IsEnabled_Lambda([this] { return !IsBusy(); })
					.ToolTipText(LOCTEXT("RescanTip", "Sorts anything new in the biome folders. Generating does this too."))
				]
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(4, 4)
			[
				Details
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(8, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
					.Text(LOCTEXT("Generate", "Generate Planet"))
					.Visibility_Lambda([this] { return IsBusy() ? EVisibility::Collapsed : EVisibility::Visible; })
					.OnClicked(this, &STerragenPanel::Generate)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("Cancel", "Cancel"))
					.Visibility_Lambda([this] { return IsBusy() ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked(this, &STerragenPanel::Cancel)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
				[
					SNew(SButton).Text(LOCTEXT("SavePreset", "Save Preset...")).OnClicked(this, &STerragenPanel::SavePreset)
					.ToolTipText(LOCTEXT("SavePresetTip", "Keeps these settings as an asset, to use again or share."))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
				[
					SNew(SButton).Text(LOCTEXT("AddSkyButton", "Add Sun and Sky")).OnClicked(this, &STerragenPanel::AddSky)
					.ToolTipText(LOCTEXT("AddSkyTip", "Lights the open level with Unreal's own sun and sky, sized for the planet. For levels that have no sun yet."))
				]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(8, 0, 0, 0).VAlign(VAlign_Center)
				[
					SNew(SOverlay)
					.Visibility_Lambda([this] { return IsBusy() ? EVisibility::HitTestInvisible : EVisibility::Hidden; })
					+ SOverlay::Slot()
					[
						SNew(SProgressBar).Percent_Lambda([this]() -> TOptional<float> { return Job ? Job->Progress.load() : 0.f; })
					]
					+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text_Lambda([this] { return Job && Job->Stage.load() ? FText::FromString(Job->Stage.load()) : FText(); })
					]
				]
			]
		]
		+ SSplitter::Slot().Value(0.28f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(8, 6, 8, 2)
			[
				Heading(LOCTEXT("Report", "Report"))
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(8, 0, 8, 8)
			[
				// The scroll bar keeps its place even when it isn't needed. If it appeared later, it would cover the ends of the lines.
				// Wrapped lines never need a sideways one, so that is left out of the window.
				SAssignNew(Report, SMultiLineEditableTextBox).IsReadOnly(true).AutoWrapText(true)
				.AlwaysShowScrollbars(true).HScrollBar(SNew(SScrollBar).Orientation(Orient_Horizontal))
				.HintText(LOCTEXT("ReportHint", "What Terragen made, and anything it noticed, appears here."))
			]
		]
	];
	ListBiomes();
}

STerragenPanel::~STerragenPanel()
{
	if (Job)
	{
		Job->bCancel = true;
		Work.Wait();
	}
}

void STerragenPanel::Say(const FString& Text)
{
	Report->SetText(FText::FromString(Text));
}

void STerragenPanel::ListBiomes()
{
	BiomeList->ClearChildren();
	const TArray<FString> Folders = TerragenBiomeFolders::Find();
	if (Folders.IsEmpty())
	{
		BiomeList->AddSlot().AutoHeight().Padding(0, 2)
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("NoBiomes", "No biome folders yet, so the built-in meadow, forest and pine highlands are used."))
		];
	}
	for (const FString& Folder : Folders)
	{
		const FString Name = FPaths::GetCleanFilename(Folder);
		BiomeList->AddSlot().AutoHeight().Padding(0, 1)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(FName::NameToDisplayString(Name, false)))
			]
			+ SHorizontalBox::Slot().FillWidth(2).VAlign(VAlign_Center).Padding(8, 0)
			[
				SNew(STextBlock).Text(Summary(TerragenBiomeFolders::Get(Folder))).ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true)
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("OpenFolder", "Folder")).ToolTipText(LOCTEXT("OpenFolderTip", "Shows the folder in the Content Browser"))
				.OnClicked_Lambda([Folder]
				{
					FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToFolders({Folder});
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[
				SNew(SButton).Text(LOCTEXT("EditBiome", "Edit")).ToolTipText(LOCTEXT("EditBiomeTip", "Opens the biome, to change how thickly things grow, which textures it uses and where it is found"))
				.OnClicked_Lambda([this, Folder]
				{
					TArray<FString> Notes;
					if (UTerragenBiome* Biome = TerragenBiomeFolders::Scan(Folder, Notes))
					{
						GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Biome);
					}
					return FReply::Handled();
				})
			]
		];
	}
}

FReply STerragenPanel::NewBiome()
{
	FText Problem;
	if (const UTerragenBiome* Biome = TerragenBiomeFolders::Create(NewBiomeName, Problem))
	{
		ListBiomes();
		const FString Folder = FPackageName::GetLongPackagePath(Biome->GetPackage()->GetName());
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToFolders({Folder});
		Say(FString::Printf(TEXT("Made %s.\n\nPut meshes, textures or materials in it. The subfolders (Trees, Rocks, Ground and so on) are there if you want to sort things yourself; anything left loose is sorted for you. Then press Generate Planet.\n\nAssets that must stay where they are can be used too: press Edit and add their folder under Linked Folders."), *Folder));
	}
	else
	{
		Say(Problem.ToString());
	}
	return FReply::Handled();
}

FReply STerragenPanel::RescanAll()
{
	TArray<FString> Notes;
	const TArray<FString> Folders = TerragenBiomeFolders::Find();
	FScopedSlowTask Slow(float(FMath::Max(Folders.Num(), 1)), LOCTEXT("Scanning", "Sorting biome folders"));
	Slow.MakeDialog();
	for (const FString& Folder : Folders)
	{
		Slow.EnterProgressFrame();
		TerragenBiomeFolders::Scan(Folder, Notes);
	}
	ListBiomes();
	Say(Notes.Num() > 0 ? FString::Join(Notes, TEXT("\n")) : TEXT("Nothing new was found."));
	return FReply::Handled();
}

FString STerragenPanel::PlanetName() const
{
	return State->Name.TrimStartAndEnd().Replace(TEXT(" "), TEXT("_"));
}

FReply STerragenPanel::Generate()
{
	if (IsBusy())
	{
		return FReply::Handled();
	}
	FString Problem;
	if (!FTerragenBuilder::CanSaveAs(PlanetName(), Problem))
	{
		Say(Problem);
		return FReply::Handled();
	}
	Builder = MakeShared<FTerragenBuilder>();
	{
		FScopedSlowTask Slow(1, LOCTEXT("Preparing", "Sorting biome folders and loading what they use"));
		Slow.MakeDialog();
		Slow.EnterProgressFrame();
		if (!Builder->Prepare(State->Settings))
		{
			Say(Builder->GetReport());
			Builder.Reset();
			return FReply::Handled();
		}
	}
	ListBiomes();
	Say(FString());
	Job = MakeShared<FJob>();
	Work = Async(EAsyncExecution::Thread, [Builder = Builder, Job = Job]
	{
		Builder->Generate([&Job](float Progress, const TCHAR* Stage)
		{
			Job->Progress = Progress;
			Job->Stage = Stage;
			return !Job->bCancel;
		});
	});
	RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &STerragenPanel::Watch));
	return FReply::Handled();
}

FReply STerragenPanel::Cancel()
{
	if (Job)
	{
		Job->bCancel = true;
	}
	return FReply::Handled();
}

FReply STerragenPanel::AddSky()
{
	for (TActorIterator<ATerragenPlanet> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		if (It->HasPlanet())
		{
			Say(FTerragenBuilder::AddSunAndSky(**It) ? TEXT("Added a sun, sky, sky light and fixed exposure. The sun lights one side of the planet at a time: rotate it to move the day. Change or replace any of them as you like.") : TEXT("This level already has a sun, so nothing was added."));
			GEditor->RedrawAllViewports();
			return FReply::Handled();
		}
	}
	Say(TEXT("There is no planet in this level yet. Generate one first."));
	return FReply::Handled();
}

EActiveTimerReturnType STerragenPanel::Watch(double Now, float Delta)
{
	if (!Work.IsReady())
	{
		return EActiveTimerReturnType::Continue;
	}
	UTerragenPlanetAsset* Planet = nullptr;
	const bool bCancelled = Builder->GetResult().bCancelled;
	if (!bCancelled)
	{
		FScopedSlowTask Slow(1, LOCTEXT("Finishing", "Baking ground textures and saving"));
		Slow.MakeDialog();
		Slow.EnterProgressFrame();
		Planet = Builder->Finish(PlanetName());
	}
	if (Planet && State->bPlaceInLevel && GEditor)
	{
		if (const ATerragenPlanet* Placed = FTerragenBuilder::Place(Planet, GEditor->GetEditorWorldContext().World()))
		{
			Builder->SetPlayerStart(*Placed);
			FTerragenBuilder::RaiseCameras(*Placed);
		}
		GEditor->RedrawAllViewports();
	}
	Say(bCancelled ? TEXT("Cancelled. No planet was changed.") : Builder->GetReport());
	Builder.Reset();
	Job.Reset();
	if (!bCancelled)
	{
		FNotificationInfo Info(Planet ? LOCTEXT("Done", "The planet is ready") : LOCTEXT("Failed", "The planet could not be made. See the Terragen report."));
		Info.ExpireDuration = 5;
		FSlateNotificationManager::Get().AddNotification(Info)->SetCompletionState(Planet ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
	}
	return EActiveTimerReturnType::Stop;
}

FReply STerragenPanel::SavePreset()
{
	FSaveAssetDialogConfig Config;
	Config.DialogTitleOverride = LOCTEXT("SavePresetTitle", "Save Planet Preset");
	Config.DefaultPath = TEXT("/Game/Terragen");
	Config.DefaultAssetName = State->Name + TEXT("Preset");
	Config.AssetClassNames.Add(UTerragenPlanetPreset::StaticClass()->GetClassPathName());
	Config.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::AllowButWarn;
	const FString Path = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().CreateModalSaveAssetDialog(Config);
	if (!Path.IsEmpty())
	{
		FString Problem;
		if (!FTerragenBuilder::SavePreset(State->Settings, FPackageName::ObjectPathToPackageName(Path), Problem))
		{
			Say(Problem);
		}
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

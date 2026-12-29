#include "Misc/AutomationTest.h"
#include "TerragenDevTools.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ImageUtils.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "TerragenBiome.h"
#include "TerragenBiomeFolders.h"
#include "TerragenBuilder.h"
#include "TerragenEditorSettings.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetAsset.h"
#include "TerragenSkyLight.h"
#include "TerragenSurfaceBaker.h"
#include "TerragenWalker.h"
#include "ToolMenus.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	/** Gives Terragen an empty biome folder of its own, and tidies up afterwards. */
	struct FTestFolder
	{
		/** Named after the test, so tests can run side by side */
		const FString Root, Planets;
		FString OldBiomes, OldPlanets;
		UEditorAssetSubsystem* Assets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>();

		explicit FTestFolder(const TCHAR* Test) : Root(FString::Printf(TEXT("/Game/Test/%sBiomes"), Test)), Planets(FString::Printf(TEXT("/Game/Test/%sPlanets"), Test))
		{
			UTerragenEditorSettings* S = GetMutableDefault<UTerragenEditorSettings>();
			OldBiomes = S->BiomeFolder.Path;
			OldPlanets = S->PlanetFolder.Path;
			Delete();
			S->BiomeFolder.Path = Root;
			S->PlanetFolder.Path = Planets;
		}
		~FTestFolder()
		{
			Delete();
			UTerragenEditorSettings* S = GetMutableDefault<UTerragenEditorSettings>();
			S->BiomeFolder.Path = OldBiomes;
			S->PlanetFolder.Path = OldPlanets;
		}
		void Delete()
		{
			for (const FString& Folder : {Root, Planets})
			{
				if (Assets->DoesDirectoryExist(Folder))
				{
					Assets->DeleteDirectory(Folder);
				}
			}
		}
		/** Copies one of the plugin's own assets, such as "Meshes/SM_Fern" */
		void Copy(const FString& From, const FString& To)
		{
			TerragenBiomeFolders::Save(Assets->DuplicateAsset(TEXT("/Terragen") / From, Root / To));
		}
	};

	const FTerragenScatter* Find(const UTerragenBiome& Biome, const TCHAR* Mesh)
	{
		return Biome.Scatter.FindByPredicate([Mesh](const FTerragenScatter& S) { return S.Mesh.GetAssetName() == Mesh; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenStartTest, "Terragen.Start", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenStartTest::RunTest(const FString&)
{
	FTestFolder Folder(TEXT("Start"));
	UWorld* World = UEditorLoadingAndSavingUtils::NewBlankMap(false);
	const ATerragenPlanet* Planet = nullptr;
	const auto Make = [&](int32 Seed)
	{
		FTerragenPlanetSettings Settings;
		Settings.Radius = 60;
		Settings.Relief = 15;
		Settings.Seed = Seed;
		FTerragenBuilder Builder;
		Builder.Prepare(Settings);
		Builder.Generate([](float, const TCHAR*) { return true; });
		Planet = FTerragenBuilder::Place(Builder.Finish(TEXT("Start")), World);
		if (TestNotNull(TEXT("Planet"), Planet))
		{
			Builder.SetPlayerStart(*Planet);
		}
		return Builder.GetReport();
	};
	TestTrue(TEXT("A Player Start is added"), Make(1).Contains(TEXT("Added a Player Start")));
	const APlayerStart* Start = nullptr;
	const auto Look = [&]
	{
		Planet = nullptr;
		Start = nullptr;
		for (TActorIterator<ATerragenPlanet> It(World); It; ++It)
		{
			Planet = *It;
		}
		for (TActorIterator<APlayerStart> It(World); It; ++It)
		{
			Start = *It;
		}
		return Planet && Planet->HasPlanet() && Start;
	};

	// ---- Undo, redo, save and open again
	GEditor->UndoTransaction();
	GEditor->UndoTransaction();
	Look();
	TestTrue(TEXT("Undoing takes both away"), !Planet && !Start);
	GEditor->RedoTransaction();
	GEditor->RedoTransaction();
	TestTrue(TEXT("Redoing brings both back"), Look());
	const FString Level = Folder.Planets / TEXT("Level");
	TestTrue(TEXT("The level is saved"), UEditorLoadingAndSavingUtils::SaveMap(World, Level));
	UEditorLoadingAndSavingUtils::NewBlankMap(false);
	World = UEditorLoadingAndSavingUtils::LoadMap(Level);
	TestTrue(TEXT("Both are there when it is opened again"), World && Look());

	// ---- New land under the old start
	if (!Planet || !TestNotNull(TEXT("It is in the level"), Start))
	{
		return false;
	}
	TestTrue(TEXT("It is in the middle"), Start->GetActorLocation().Equals(FVector(0, 0, 120), 1));
	TestTrue(TEXT("It stands upright"), Start->GetActorUpVector().Equals(FVector::UpVector, 0.01));
	int32 Moves = 0;
	for (int32 Seed = 2; Seed <= 6; ++Seed)
	{
		Moves += Make(Seed).Contains(TEXT("Moved the Player Start"));
		const FTerragenSurfaceSample Ground = Planet->SampleSurface(Start->GetActorLocation());
		const double Above = (Start->GetActorLocation() - Ground.Position) | Ground.Up;
		TestTrue(FString::Printf(TEXT("Seed %d: it stands on dry ground (%.0f cm above it, water %.0f cm)"), Seed, Above, Ground.WaterDepth), Above >= 50 && Above <= 1000 && Ground.WaterDepth <= 0);
	}
	TestTrue(TEXT("It had to move at least once"), Moves > 0);
	const FVector Before = Start->GetActorLocation();
	Make(6);
	TestEqual(TEXT("The same land leaves it alone"), Start->GetActorLocation(), Before);

	// One that somebody else placed is never moved
	const FVector Buried(0, 0, Planet->GetActorLocation().Z);
	const APlayerStart* Other = World->SpawnActor<APlayerStart>(Buried + FVector(0, 0, 3000), FRotator::ZeroRotator);
	TestTrue(TEXT("The report warns about one under the ground"), Make(6).Contains(TEXT("is under the ground")));
	TestTrue(TEXT("It stays where it is"), Other->GetActorLocation().Equals(Buried + FVector(0, 0, 3000)));

	// ---- In an Open World level, things unload when you walk away from them. None of ours may
	World = GEditor->NewMap(true);
	TestTrue(TEXT("It is an Open World level"), World->IsPartitionedWorld());
	Make(6);
	FTerragenBuilder::AddSunAndSky(*Planet);
	for (UClass* Kind : {ATerragenPlanet::StaticClass(), APlayerStart::StaticClass(), ADirectionalLight::StaticClass(), ASkyAtmosphere::StaticClass(), ATerragenSkyLight::StaticClass(), APostProcessVolume::StaticClass()})
	{
		const TActorIterator<AActor> Ours(World, Kind);
		TestTrue(FString::Printf(TEXT("%s is there and never unloads"), *Kind->GetName()), Ours && !Ours->GetIsSpatiallyLoaded());
	}
	UEditorLoadingAndSavingUtils::NewBlankMap(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenFolderTest, "Terragen.Folders", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTerragenFolderTest::RunTest(const FString&)
{
	FTestFolder Folder(TEXT("Folders"));
	FText Problem;
	for (const TCHAR* Bad : {TEXT(""), TEXT("   "), TEXT("Pine/Mountains"), TEXT("What?"), TEXT("A.B")})
	{
		TestNull(FString::Printf(TEXT("A biome called '%s'"), Bad), TerragenBiomeFolders::Create(Bad, Problem));
		TestFalse(TEXT("The reason is given"), Problem.IsEmpty());
	}
	UTerragenBiome* Biome = TerragenBiomeFolders::Create(TEXT("Pine Mountains"), Problem);
	if (!TestNotNull(TEXT("New biome"), Biome))
	{
		return false;
	}
	const FString Path = Folder.Root / TEXT("Pine_Mountains");
	TestNull(TEXT("The same name again"), TerragenBiomeFolders::Create(TEXT("Pine Mountains"), Problem));
	TestTrue(TEXT("The folder is found"), TerragenBiomeFolders::Find().Contains(Path));
	TestTrue(TEXT("Pine mountains are cold"), Biome->Temperature.Max < 0.5f);

	// ---- An empty folder still makes a planet
	{
		FTerragenBuilder Builder;
		TestTrue(TEXT("An empty biome works"), Builder.Prepare(FTerragenPlanetSettings()));
		TestTrue(TEXT("It borrows plants"), Builder.GetReport().Contains(TEXT("borrows plants")));
	}

	// ---- Settings that cannot work, which only a command line or a script can give
	{
		FTerragenPlanetSettings Bad;
		Bad.Radius = 5000;
		Bad.BiomePatchSize = 0;
		FString Report;
		TestNull(TEXT("A planet with bad settings"), FTerragenBuilder::Build(Bad, TEXT("Bad"), [](float, const TCHAR*) { return true; }, Report));
		TestTrue(TEXT("Every bad one is named"), Report.Contains(TEXT("Radius is 5000. It must be between 50 and 2600.")) && Report.Contains(TEXT("Biome Patch Size is 0.")));
		FTerragenPlanetSettings Empty;
		Empty.Biomes.AddDefaulted();
		FTerragenBuilder Builder;
		TestFalse(TEXT("A list without a biome in it"), Builder.Prepare(Empty));
		TestTrue(TEXT("The report says why"), Builder.GetReport().Contains(TEXT("None of the biomes in the list")));
	}

	// ---- Sorting
	Folder.Copy(TEXT("Meshes/SM_PineTreeA"), TEXT("Pine_Mountains/SM_OldPine_01"));
	Folder.Copy(TEXT("Meshes/SM_PineTreeC"), TEXT("Pine_Mountains/Mesh_12"));
	Folder.Copy(TEXT("Meshes/SM_BoulderA"), TEXT("Pine_Mountains/Granite_Big"));
	Folder.Copy(TEXT("Meshes/SM_GrassTuft"), TEXT("Pine_Mountains/Pack/Grass_Clump_a"));
	Folder.Copy(TEXT("Meshes/SM_LeafyBush"), TEXT("Pine_Mountains/Pack/S_Juniper"));
	Folder.Copy(TEXT("Meshes/SM_BoulderB"), TEXT("Pine_Mountains/Trees/Thing_07"));
	Folder.Copy(TEXT("Meshes/SM_PineTreeB"), TEXT("Pine_Mountains/Trees/Tree_Billboard"));
	Folder.Copy(TEXT("Textures/T_ForestFloor_Color"), TEXT("Pine_Mountains/Ground/Moss_2K_BaseColor"));
	Folder.Copy(TEXT("Textures/T_ForestFloor_Normal"), TEXT("Pine_Mountains/Ground/Moss_2K_Normal"));
	Folder.Copy(TEXT("Textures/T_ForestFloor_ORH"), TEXT("Pine_Mountains/Ground/Moss_2K_ORH"));
	Folder.Copy(TEXT("Textures/T_Noise"), TEXT("Pine_Mountains/Ground/Moss_2K_Opacity"));
	Folder.Copy(TEXT("Textures/T_PaleRock_Color"), TEXT("Pine_Mountains/Crag_Stone_D"));
	Folder.Copy(TEXT("Textures/T_PaleRock_Normal"), TEXT("Pine_Mountains/Crag_Stone_N"));
	Folder.Copy(TEXT("Textures/T_Noise"), TEXT("Pine_Mountains/Crag_Stone_Extra"));
	TArray<FString> Notes;
	TestTrue(TEXT("Scanning finds the same biome"), TerragenBiomeFolders::Scan(Path, Notes) == Biome);
	for (const FString& Note : Notes) { AddInfo(Note); }
	const TPair<const TCHAR*, ETerragenLayer> Wanted[] =
	{
		{TEXT("SM_OldPine_01"), ETerragenLayer::Tall}, {TEXT("Mesh_12"), ETerragenLayer::Tall}, {TEXT("Granite_Big"), ETerragenLayer::Rock},
		{TEXT("Grass_Clump_a"), ETerragenLayer::GroundCover}, {TEXT("S_Juniper"), ETerragenLayer::WaistHigh}, {TEXT("Thing_07"), ETerragenLayer::Tall}
	};
	for (const auto& W : Wanted)
	{
		const FTerragenScatter* S = Find(*Biome, W.Key);
		TestTrue(FString::Printf(TEXT("%s is in the right layer"), W.Key), S && S->Layer == W.Value);
	}
	TestEqual(TEXT("Nothing else was added"), Biome->Scatter.Num(), int32(UE_ARRAY_COUNT(Wanted)));
	TestEqual(TEXT("Ground colour"), Biome->Ground.BaseColor.GetAssetName(), FString(TEXT("Moss_2K_BaseColor")));
	TestEqual(TEXT("Ground normal"), Biome->Ground.Normal.GetAssetName(), FString(TEXT("Moss_2K_Normal")));
	TestEqual(TEXT("Ground packed map"), Biome->Ground.Packed.GetAssetName(), FString(TEXT("Moss_2K_ORH")));
	TestEqual(TEXT("Cliff colour"), Biome->Cliff.BaseColor.GetAssetName(), FString(TEXT("Crag_Stone_D")));
	TestFalse(TEXT("Shore is left to the built-in one"), Biome->Shore.HasSource());

	// ---- Changes made by hand stay
	Biome->Trees = 3.21f;
	Biome->Ground.TileSize = 7;
	Biome->Scatter.FindByPredicate([](const FTerragenScatter& S) { return S.Mesh.GetAssetName() == TEXT("S_Juniper"); })->Share = 5;
	TerragenBiomeFolders::Save(Biome);
	Folder.Copy(TEXT("Meshes/SM_Fern"), TEXT("Pine_Mountains/Lady_Fern"));
	Folder.Assets->DeleteAsset(Path / TEXT("Granite_Big"));
	Notes.Reset();
	TerragenBiomeFolders::Scan(Path, Notes);
	TestNotNull(TEXT("A new mesh is added"), Find(*Biome, TEXT("Lady_Fern")));
	TestNull(TEXT("A deleted mesh is dropped"), Find(*Biome, TEXT("Granite_Big")));
	TestEqual(TEXT("Tree density stays"), Biome->Trees, 3.21f);
	TestEqual(TEXT("Tile size stays"), Biome->Ground.TileSize, 7.f);
	TestEqual(TEXT("Share stays"), Find(*Biome, TEXT("S_Juniper"))->Share, 5.f);
	Notes.Reset();
	TerragenBiomeFolders::Scan(Path, Notes);
	for (const FString& Note : Notes) { AddInfo(TEXT("Again: ") + Note); }

	// ---- So does the biome when its folder is renamed
	const FString NewPath = Folder.Root / TEXT("High_Pines");
	// Unreal 5.8 complains about renaming a texture that it still shows a stand-in for. Now and then one stays that way right after
	// its file was copied: the data is ready, but the texture is no longer on the list of those to finish. Loading it afresh helps.
	TArray<TStrongObjectPtr<UTexture>> Loaded;
	int32 NotInMemory = 0, StillBusy = 0, Stuck = 0;
	for (const FString& File : Folder.Assets->ListAssets(Path))
	{
		NotInMemory += !FindObject<UObject>(nullptr, *File);
		if (UTexture* Texture = Cast<UTexture>(Folder.Assets->LoadAsset(File)))
		{
			StillBusy += Texture->IsCompiling();
			Texture->BlockOnAnyAsyncBuild();
			if (Texture->IsCompiling())
			{
				++Stuck;
				Texture->UpdateResource();
				Texture->BlockOnAnyAsyncBuild();
			}
			TestFalse(FString::Printf(TEXT("%s is still being prepared"), *File), Texture->IsCompiling());
			Loaded.Emplace(Texture);
		}
	}
	AddInfo(FString::Printf(TEXT("Before renaming: %d files were not in memory, %d of %d textures were still being prepared, %d were stuck"), NotInMemory, StillBusy, Loaded.Num(), Stuck));
	TestTrue(TEXT("Renamed the folder"), Folder.Assets->RenameDirectory(Path, NewPath));
	const UTerragenBiome* Renamed = TerragenBiomeFolders::Scan(NewPath, Notes);
	if (TestNotNull(TEXT("Biome in the renamed folder"), Renamed))
	{
		TestEqual(TEXT("Its density"), Renamed->Trees, 3.21f);
		TestEqual(TEXT("Its name"), Renamed->DisplayName.ToString(), FString(TEXT("High Pines")));
		TestEqual(TEXT("Its meshes"), Renamed->Scatter.Num(), 6);
	}

	// ---- A file that a mesh needs has gone missing
	Folder.Copy(TEXT("Materials/M_TerragenPlant"), TEXT("High_Pines/M_Lost"));
	UStaticMesh* Fern = Cast<UStaticMesh>(Folder.Assets->LoadAsset(NewPath / TEXT("Lady_Fern")));
	if (TestNotNull(TEXT("The fern"), Fern))
	{
		const auto Report = []
		{
			FTerragenBuilder Builder;
			Builder.Prepare(FTerragenPlanetSettings());
			return Builder.GetReport();
		};
		TestFalse(TEXT("Nothing is missing yet"), Report().Contains(TEXT("are missing")));
		Fern->SetMaterial(0, Cast<UMaterialInterface>(Folder.Assets->LoadAsset(NewPath / TEXT("M_Lost"))));
		TerragenBiomeFolders::Save(Fern);
		IAssetRegistry::GetChecked().ScanModifiedAssetFiles({FPackageName::LongPackageNameToFilename(NewPath / TEXT("Lady_Fern"), FPackageName::GetAssetPackageExtension())});
		TestFalse(TEXT("Still nothing missing"), Report().Contains(TEXT("are missing")));
		Folder.Assets->DeleteAsset(NewPath / TEXT("M_Lost"));
		TestTrue(TEXT("The missing file is named"), Report().Contains(TEXT("M_Lost (used by Lady_Fern)")));
	}

	// ---- A mesh with the same name as its folder
	Folder.Copy(TEXT("Meshes/SM_BroadleafTreeA"), TEXT("Oak/Oak"));
	UTerragenBiome* Oak = TerragenBiomeFolders::Scan(Folder.Root / TEXT("Oak"), Notes);
	if (TestNotNull(TEXT("A biome beside a mesh of the same name"), Oak))
	{
		TestNotNull(TEXT("The mesh is in it"), Find(*Oak, TEXT("Oak")));
		TestTrue(TEXT("It is found again"), TerragenBiomeFolders::Get(Folder.Root / TEXT("Oak")) == Oak);
		TestEqual(TEXT("It has the folder's name"), Oak->DisplayName.ToString(), FString(TEXT("Oak")));
	}

	// ---- Files that this Unreal cannot read are reported and never touched
	const auto Damaged = [&](const TCHAR* Name)
	{
		const FString File = FPackageName::LongPackageNameToFilename(Folder.Root / Name, FPackageName::GetAssetPackageExtension());
		FFileHelper::SaveStringToFile(TEXT("From the future"), *File);
		return File;
	};
	AddExpectedErrorPlain(TEXT("Package is unloadable"), EAutomationExpectedErrorFlags::Contains, 0);
	AddExpectedErrorPlain(TEXT("Check that the file is of the expected type and not corrupted"), EAutomationExpectedErrorFlags::Contains, 0);
	const FString BadBiome = Damaged(TEXT("Willow/Willow")), BadMesh = Damaged(TEXT("Oak/Bent_Oak"));
	Notes.Reset();
	TestNull(TEXT("A damaged biome"), TerragenBiomeFolders::Scan(Folder.Root / TEXT("Willow"), Notes));
	TestTrue(TEXT("Its name is given"), FString::Join(Notes, TEXT(" ")).Contains(TEXT("Willow cannot be read")));
	if (Oak)
	{
		const FSoftObjectPath Bent(Folder.Root / TEXT("Oak/Bent_Oak.Bent_Oak"));
		Oak->Scatter.AddDefaulted_GetRef().Mesh = TSoftObjectPtr<UStaticMesh>(Bent);
		Notes.Reset();
		TerragenBiomeFolders::Scan(Folder.Root / TEXT("Oak"), Notes);
		TestNotNull(TEXT("A damaged mesh keeps its settings"), Find(*Oak, TEXT("Bent_Oak")));
		TestTrue(TEXT("Its name is given too"), FString::Join(Notes, TEXT(" ")).Contains(TEXT("could not read Bent_Oak")));
	}
	FString Text;
	for (const FString& File : {BadBiome, BadMesh})
	{
		TestTrue(TEXT("The file is as it was"), FFileHelper::LoadFileToString(Text, *File) && Text == TEXT("From the future"));
		IFileManager::Get().Delete(*File);
	}

	// ---- Presets, and that neither they nor planets replace something else
	FString Reason;
	TerragenBiomeFolders::Save(Folder.Assets->DuplicateAsset(TEXT("/Terragen/Meshes/SM_BoulderA"), Folder.Planets / TEXT("Rock")));
	TestFalse(TEXT("A name that is taken"), FTerragenBuilder::CanSaveAs(TEXT("Rock"), Reason));
	TestTrue(TEXT("A new name"), FTerragenBuilder::CanSaveAs(TEXT("Pebble"), Reason));
	FTerragenPlanetSettings Settings;
	for (const int32 Seed : {41, 42})
	{
		Settings.Seed = Seed;
		const UTerragenPlanetPreset* Preset = FTerragenBuilder::SavePreset(Settings, Folder.Planets / TEXT("Small"), Reason);
		TestTrue(TEXT("The preset holds the settings"), Preset && Preset->Settings.Seed == Seed);
		TestTrue(TEXT("It has a file"), FPackageName::DoesPackageExist(Folder.Planets / TEXT("Small")));
	}
	Reason.Reset();
	TestNull(TEXT("A preset with a name that is taken"), FTerragenBuilder::SavePreset(Settings, Folder.Planets / TEXT("Rock"), Reason));
	TestTrue(TEXT("The reason is given"), Reason.Contains(TEXT("Choose another name")));
	TestNotNull(TEXT("The rock is still there"), Cast<UStaticMesh>(Folder.Assets->LoadAsset(Folder.Planets / TEXT("Rock"))));

	// ---- Unreal's settings for new projects are heavy for a small card, and the report says so
	TestTrue(TEXT("Nothing to say about light settings"), FTerragenBuilder::AboutSettings(4, false, false).IsEmpty());
	TestTrue(TEXT("Lumen is heavy for a small card"), FTerragenBuilder::AboutSettings(4, true, false).Contains(TEXT("uses Lumen.")));
	TestTrue(TEXT("So are both together"), FTerragenBuilder::AboutSettings(4, true, true).Contains(TEXT("uses Lumen and virtual shadow maps.")));
	TestTrue(TEXT("They are fine on a big card"), FTerragenBuilder::AboutSettings(16, true, true).IsEmpty());
	TestTrue(TEXT("Without a card there is nothing to say"), FTerragenBuilder::AboutSettings(0, true, true).IsEmpty());
	return true;
}

// ---------------------------------------------------------------- The Terragen window

namespace
{
	TSharedPtr<SWidget> FindWidget(const TSharedRef<SWidget>& Root, TFunctionRef<bool(SWidget&)> Wanted)
	{
		if (Wanted(*Root))
		{
			return Root;
		}
		FChildren* Children = Root->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I)
		{
			if (const TSharedPtr<SWidget> Found = FindWidget(Children->GetChildAt(I), Wanted))
			{
				return Found;
			}
		}
		return nullptr;
	}

	bool Says(SWidget& Root, const FString& Text)
	{
		return FindWidget(Root.AsShared(), [&Text](SWidget& W) { return W.GetType() == TEXT("STextBlock") && static_cast<STextBlock&>(W).GetText().ToString() == Text; }).IsValid();
	}

	void Photograph(const TSharedRef<SWidget>& Widget, const FString& Name)
	{
		TArray<FColor> Colors;
		FIntVector Size;
		if (FSlateApplication::Get().TakeScreenshot(Widget, Colors, Size))
		{
			for (FColor& C : Colors) { C.A = 255; }
			FString Out = FPaths::ProjectSavedDir() / TEXT("Terragen/Panel");
			FParse::Value(FCommandLine::Get(), TEXT("TerragenShots="), Out);
			FImageUtils::SaveImageByExtension(*(Out / Name + TEXT(".png")), FImageView(Colors.GetData(), Size.X, Size.Y));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenMaterialTest, "Terragen.Materials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FTerragenMaterialTest::RunTest(const FString&)
{
	// A biome whose ground is a material instead of textures, as many packs have it
	const FTestFolder Folder(TEXT("Materials"));
	UTexture2D* Color = LoadObject<UTexture2D>(nullptr, TEXT("/Terragen/Textures/T_PaleRock_Color.T_PaleRock_Color"));
	UTexture2D* Normal = LoadObject<UTexture2D>(nullptr, TEXT("/Terragen/Textures/T_PaleRock_Normal.T_PaleRock_Normal"));
	if (!TestNotNull(TEXT("Built-in textures"), Color) || !TestNotNull(TEXT("Built-in textures"), Normal))
	{
		return true;
	}
	UMaterial* Material = NewObject<UMaterial>(CreatePackage(*(Folder.Root / TEXT("Stones/Ground/M_Stones"))), TEXT("M_Stones"), RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(Material);
	const auto Show = [Material](UTexture2D* Texture, EMaterialSamplerType Kind, EMaterialProperty To)
	{
		UMaterialExpressionTextureSample* E = CastChecked<UMaterialExpressionTextureSample>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureSample::StaticClass()));
		E->Texture = Texture;
		E->SamplerType = Kind;
		UMaterialEditingLibrary::ConnectMaterialProperty(E, TEXT("RGB"), To);
	};
	const auto Number = [Material](float Value, EMaterialProperty To)
	{
		UMaterialExpressionConstant* E = CastChecked<UMaterialExpressionConstant>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConstant::StaticClass()));
		E->R = Value;
		UMaterialEditingLibrary::ConnectMaterialProperty(E, TEXT(""), To);
	};
	Show(Color, SAMPLERTYPE_Color, MP_BaseColor);
	Show(Normal, SAMPLERTYPE_Normal, MP_Normal);
	Number(0.75f, MP_Roughness);
	Number(0.5f, MP_AmbientOcclusion);
	UMaterialEditingLibrary::RecompileMaterial(Material);

	TArray<FString> Notes;
	const UTerragenBiome* Biome = TerragenBiomeFolders::Scan(Folder.Root / TEXT("Stones"), Notes);
	if (!TestNotNull(TEXT("Biome"), Biome) || !TestTrue(TEXT("The material is the ground"), Biome->Ground.Material.Get() == Material))
	{
		AddInfo(FString::Join(Notes, TEXT("\n")));
		return true;
	}

	// It should come out the same as the textures it shows
	FTerragenSurface Plain;
	Plain.BaseColor = Color;
	Plain.Normal = Normal;
	FTerragenSurfaceBaker Baker;
	Baker.Add(Biome->Ground, TEXT("Material"));
	Baker.Add(Plain, TEXT("Textures"));
	UTexture2DArray* Colors = NewObject<UTexture2DArray>(), *Normals = NewObject<UTexture2DArray>();
	const int32 Size = 512;
	Notes.Reset();
	Baker.Bake(*Colors, *Normals, Size, Notes);
	TestEqual(TEXT("Notes"), FString::Join(Notes, TEXT("\n")), FString());
	TArray64<uint8> C, N;
	Colors->Source.GetMipData(C, 0);
	Normals->Source.GetMipData(N, 0);
	const int64 Pixels = int64(Size) * Size;
	double Off = 0, OffTurned = 0, OffNormal = 0, Roughness = 0, Occlusion = 0;
	for (int64 I = 0; I < Pixels; ++I)
	{
		const int64 Other = (Pixels + I) * 4, Turned = (Pixels + (I % Size) * Size + I / Size) * 4;
		for (int32 K = 0; K < 3; ++K)
		{
			Off += FMath::Abs(int32(C[I * 4 + K]) - C[Other + K]);
			OffTurned += FMath::Abs(int32(C[I * 4 + K]) - C[Turned + K]);
		}
		OffNormal += FMath::Abs(int32(N[I * 4 + 1]) - N[Other + 1]) + FMath::Abs(int32(N[I * 4 + 2]) - N[Other + 2]);
		Roughness += N[I * 4];
		Occlusion += N[I * 4 + 3];
	}
	Off /= Pixels * 3;
	OffTurned /= Pixels * 3;
	OffNormal /= Pixels * 2;
	Roughness /= Pixels * 255;
	Occlusion /= Pixels * 255;
	AddInfo(FString::Printf(TEXT("Colours differ by %.1f of 255 (%.1f if turned), normals by %.1f. Roughness %.2f, occlusion %.2f"), Off, OffTurned, OffNormal, Roughness, Occlusion));
	TestTrue(TEXT("Same colours"), Off < 8);
	TestTrue(TEXT("Same way up"), Off < OffTurned);
	TestTrue(TEXT("Same normals"), OffNormal < 8);
	TestTrue(TEXT("Roughness"), FMath::IsNearlyEqual(Roughness, 0.75, 0.03));
	TestTrue(TEXT("Occlusion"), FMath::IsNearlyEqual(Occlusion, 0.5, 0.03));
	return true;
}

/** Makes a planet using nothing but the window's own buttons. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerragenPanelTest, "Terragen.Panel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FTerragenPanelTest::RunTest(const FString&)
{
	struct FRun
	{
		FTestFolder Folder{TEXT("Panel")};
		TSharedPtr<SDockTab> Tab;
		int32 Step = 0, Frames = 0;
		double Since = FPlatformTime::Seconds();
		FString Report;
		TArray<FString> Linked;
		FVector WalkedFrom = FVector::ZeroVector;
		FVector LookedAlong = FVector::ZeroVector;
		/** Where the feet were, how fast the slower one moved in each frame, and how fast the player did */
		FVector Feet[2] = {FVector::ZeroVector, FVector::ZeroVector};
		TArray<double> Slides, Speeds;
		TArray<double> Turns;
	};
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	// -PanelAssets=/Game/Oaks+/Game/Rocks makes the biome from real asset packs instead of three simple meshes
	FString Linked;
	FParse::Value(FCommandLine::Get(), TEXT("PanelAssets="), Linked);
	Linked.ParseIntoArray(Run->Linked, TEXT("+"));
	UEditorLoadingAndSavingUtils::NewBlankMap(false);
	// -PanelOpenWorld tries it in an Open World level
	if (FParse::Param(FCommandLine::Get(), TEXT("PanelOpenWorld")))
	{
		GEditor->NewMap(true);
	}
	UToolMenu* Tools = UToolMenus::Get()->FindMenu("LevelEditor.MainMenu.Tools");
	const FToolMenuSection* Section = Tools ? Tools->FindSection("Terragen") : nullptr;
	TestTrue(TEXT("It is in the Tools menu"), Section && Section->FindEntry("OpenTerragen"));
	Run->Tab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("Terragen")));
	if (!TestTrue(TEXT("The window opens"), Run->Tab.IsValid()))
	{
		return false;
	}

	AddCommand(new FFunctionLatentCommand([this, Run]
	{
		const TSharedRef<SWidget> Panel = Run->Tab->GetContent();
		const auto Press = [&](const TCHAR* Label)
		{
			const TSharedPtr<SWidget> Button = FindWidget(Panel, [Label](SWidget& W) { return W.GetType() == TEXT("SButton") && Says(W, Label); });
			if (TestTrue(FString::Printf(TEXT("There is a button '%s'"), Label), Button.IsValid()))
			{
				StaticCastSharedPtr<SButton>(Button)->SimulateClick();
			}
		};
		const auto Report = [&] { return StaticCastSharedPtr<SMultiLineEditableTextBox>(FindWidget(Panel, [](SWidget& W) { return W.GetType() == TEXT("SMultiLineEditableTextBox"); }))->GetText().ToString(); };
		UWorld* World = GEditor->GetEditorWorldContext().World();
		const double Waited = FPlatformTime::Seconds() - Run->Since;
		++Run->Frames;
		if (Run->Frames < 20 || Waited < 1)
		{
			return false;
		}
		const auto Next = [&] { ++Run->Step; Run->Frames = 0; Run->Since = FPlatformTime::Seconds(); return false; };
		const auto FindWalker = [&]() -> const ATerragenWalker*
		{
			const APlayerController* Player = GEditor->PlayWorld ? GEditor->PlayWorld->GetFirstPlayerController() : nullptr;
			return Player ? Cast<ATerragenWalker>(Player->GetPawn()) : nullptr;
		};

		// One foot at a time should stand still on the ground. Both sliding looks like skating.
		const auto WatchSteps = [&](double After)
		{
			const ATerragenWalker* Walker = FindWalker();
			if (!Walker || !Walker->GetPlanet() || !Walker->GetMesh()->GetSkeletalMeshAsset())
			{
				return;
			}
			const FVector Up = Walker->GetPlanet()->GetUpVector(Walker->GetActorLocation());
			const FVector Feet[2] = {Walker->GetMesh()->GetSocketLocation(TEXT("ball_l")), Walker->GetMesh()->GetSocketLocation(TEXT("ball_r"))};
			if (Waited > After && FApp::GetDeltaTime() > 0)
			{
				const auto Speed = [&](int32 K) { return FVector::VectorPlaneProject(Feet[K] - Run->Feet[K], Up).Size() / FApp::GetDeltaTime(); };
				Run->Slides.Add(FMath::Min(Speed(0), Speed(1)));
				Run->Speeds.Add(FVector::VectorPlaneProject(Walker->GetVelocity(), Up).Size());
			}
			Run->Feet[0] = Feet[0];
			Run->Feet[1] = Feet[1];
		};
		// Look at the frames in which a foot stands best: while running, both are in the air most of the time
		const auto CheckSteps = [&](const TCHAR* What, double Least, double Most, double Standing)
		{
			// Without the mannequin there are no feet to watch
			if (Run->Slides.Num() > 10)
			{
				Run->Slides.Sort();
				Run->Speeds.Sort();
				const double Speed = Run->Speeds[Run->Speeds.Num() / 2], Slide = Run->Slides[int32(Run->Slides.Num() * Standing)];
				AddInfo(FString::Printf(TEXT("%s: %.1f m/s. The foot on the ground slides at %.2f m/s, or %.2f in half of all frames"), What, Speed / 100, Slide / 100, Run->Slides[Run->Slides.Num() / 2] / 100));
				TestTrue(FString::Printf(TEXT("%s has the right speed"), What), Speed > Least && Speed < Most);
				TestTrue(FString::Printf(TEXT("%s keeps a foot on the ground"), What), Slide < Speed * 0.15);
			}
			Run->Slides.Reset();
			Run->Speeds.Reset();
		};

		switch (Run->Step)
		{
		case 0:
			Photograph(Panel, TEXT("1_start"));
			StaticCastSharedPtr<SEditableTextBox>(FindWidget(Panel, [](SWidget& W) { return W.GetType() == TEXT("SEditableTextBox"); }))->SetText(FText::FromString(TEXT("Panel Forest")));
			Press(TEXT("New Biome"));
			TestTrue(TEXT("The new biome is listed"), Says(*Panel, TEXT("Panel Forest")));
			if (Run->Linked.IsEmpty())
			{
				Run->Folder.Copy(TEXT("Meshes/SM_BroadleafTreeA"), TEXT("Panel_Forest/SM_Oak"));
				Run->Folder.Copy(TEXT("Meshes/SM_Fern"), TEXT("Panel_Forest/SM_Fern"));
				Run->Folder.Copy(TEXT("Meshes/SM_BoulderA"), TEXT("Panel_Forest/SM_Boulder"));
			}
			else if (UTerragenBiome* Biome = LoadObject<UTerragenBiome>(nullptr, *(Run->Folder.Root / TEXT("Panel_Forest/Panel_Forest"))); TestNotNull(TEXT("The new biome"), Biome))
			{
				for (const FString& Path : Run->Linked)
				{
					Biome->LinkedFolders.AddDefaulted_GetRef().Path = Path;
				}
			}
			return Next();
		case 1:
			Photograph(Panel, TEXT("2_new_biome"));
			Press(TEXT("Rescan Folders"));
			TestTrue(TEXT("The report names the oak"), !Run->Linked.IsEmpty() || Report().Contains(TEXT("SM_Oak")));
			return Next();
		case 2:
			Photograph(Panel, TEXT("3_scanned"));
			for (TObjectIterator<UObject> It; It; ++It)
			{
				if (It->GetClass()->GetName() == TEXT("TerragenPanelState") && !It->HasAnyFlags(RF_ClassDefaultObject))
				{
					FindFProperty<FStrProperty>(It->GetClass(), TEXT("Name"))->SetPropertyValue_InContainer(*It, TEXT("Panel Planet"));
					FindFProperty<FStructProperty>(It->GetClass(), TEXT("Settings"))->ContainerPtrToValuePtr<FTerragenPlanetSettings>(*It)->Radius = 150;
				}
			}
			// An empty level opens with the camera at the origin, where the ground will be
			if (TestNotNull(TEXT("The editor's view"), GCurrentLevelEditingViewportClient))
			{
				AddInfo(FString::Printf(TEXT("The editor's camera starts at %s"), *GCurrentLevelEditingViewportClient->GetViewLocation().ToCompactString()));
				GCurrentLevelEditingViewportClient->SetViewLocation(FVector::ZeroVector);
			}
			Press(TEXT("Generate Planet"));
			Run->Report = Report();
			return Next();
		case 3:
			Photograph(Panel, TEXT("4_busy"));
			return Next();
		case 4:
			if (Report().IsEmpty() && Waited < 90)
			{
				return false;
			}
			AddInfo(Report());
			TestTrue(TEXT("The report describes the planet"), Report().Contains(TEXT("Planet")) && !Report().Contains(TEXT("Problems")));
			TestTrue(TEXT("The planet is in the level"), bool(TActorIterator<ATerragenPlanet>(World)));
			Photograph(Panel, TEXT("5_report"));
			Press(TEXT("Add Sun and Sky"));
			TestTrue(TEXT("There is a sun"), bool(TActorIterator<ADirectionalLight>(World)));
			if (const TActorIterator<ATerragenPlanet> Planet(World); Planet && GCurrentLevelEditingViewportClient)
			{
				const FVector Eye = GCurrentLevelEditingViewportClient->GetViewLocation();
				const FTerragenSurfaceSample Ground = Planet->SampleSurface(Eye);
				TestTrue(TEXT("The editor looks from above the ground"), ((Eye - Ground.Position) | Ground.Up) > Ground.WaterDepth + 150);
				GCurrentLevelEditingViewportClient->SetRealtime(true);
			}
			return Next();
		case 5:
			if (Waited < 8)
			{
				return false;
			}
			if (const TSharedPtr<SWindow> Window = FGlobalTabmanager::Get()->GetRootWindow())
			{
				Photograph(Window.ToSharedRef(), TEXT("6_level"));
			}
			Press(TEXT("Add Sun and Sky"));
			TestTrue(TEXT("A second sun is refused"), Report().Contains(TEXT("already has a sun")));
			{
				FRequestPlaySessionParams Play;
				Play.DestinationSlateViewport = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstActiveViewport();
				GEditor->RequestPlaySession(Play);
			}
			return Next();
		case 6:
		{
			const ATerragenWalker* Walker = FindWalker();
			const bool bStands = Walker && Walker->GetCharacterMovement()->IsMovingOnGround();
			if (!bStands && Waited < 30)
			{
				return false;
			}
			for (TActorIterator<ATerragenPlanet> It(GEditor->PlayWorld); It; ++It)
			{
				AddInfo(FString::Printf(TEXT("While playing: walker at %s, %s"), Walker ? *Walker->GetActorLocation().ToCompactString() : TEXT("nowhere"), *It->GetStatusText()));
			}
			if (TestTrue(TEXT("Playing puts someone on the ground"), bStands))
			{
				TestTrue(TEXT("In the middle of the level"), Walker->GetActorLocation().Size() < 1500);
				TestTrue(TEXT("Not in the ground"), Walker->Sunk < 5);
				// The editor's own tiles must not come along into the game
				TSet<FVector> Places;
				int32 Twice = 0;
				Walker->GetPlanet()->ForEachComponent<UPrimitiveComponent>(false, [&](const UPrimitiveComponent* C)
				{
					bool bSeen = false;
					if (C->IsRegistered() && C->GetClass()->GetName() == TEXT("TerragenTileComponent"))
					{
						Places.Add(C->Bounds.Origin, &bSeen);
						Twice += bSeen;
					}
				});
				TestTrue(TEXT("There is land"), Places.Num() > 5);
				TestEqual(TEXT("Tiles that are there twice"), Twice, 0);
				// Hold W down, as a player would after clicking into the picture
				Run->WalkedFrom = Walker->GetActorLocation();
				FSlateApplication::Get().SetAllUserFocusToGameViewport();
				FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::W, FModifierKeysState(), 0, false, 'W', 'W'));
			}
			return Next();
		}
		case 7:
		{
			const ATerragenWalker* Walker = FindWalker();
			APlayerController* Player = GEditor->PlayWorld ? GEditor->PlayWorld->GetFirstPlayerController() : nullptr;
			if (Waited < 2.5)
			{
				WatchSteps(1);
				if (Player)
				{
					// A mouse that reports unevenly, as real ones do
					Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), EKeys::MouseX, Run->Frames % 2 ? 4.f : 20.f, FApp::GetDeltaTime(), 1, FPlatformTime::Cycles64()));
					const FVector Along = Player->PlayerCameraManager->GetCameraRotation().Vector();
					Run->Turns.Add(FMath::RadiansToDegrees(FMath::Acos(FMath::Min(Along | Run->LookedAlong, 1.0))));
					Run->LookedAlong = Along;
				}
				return false;
			}
			if (Walker && Player)
			{
				const FVector Eye = Player->PlayerCameraManager->GetCameraLocation(), Along = Player->PlayerCameraManager->GetCameraRotation().Vector();
				const FTerragenSurfaceSample Ground = Walker->GetPlanet()->SampleSurface(Eye);
				TestTrue(TEXT("The camera is behind the player"), ((Walker->GetActorLocation() - Eye).GetSafeNormal() | Along) > 0.95 && FVector::Dist(Eye, Walker->GetActorLocation()) > 150);
				TestTrue(TEXT("The camera is above the land and water"), ((Eye - Ground.Position) | Ground.Up) > Ground.WaterDepth + 10);
				// How much one frame's turn differs from the next, compared with an average turn. The mouse itself: 1.33.
				double Total = 0, Change = 0;
				for (int32 I = 30; I < Run->Turns.Num(); ++I)
				{
					Total += Run->Turns[I];
					Change += FMath::Abs(Run->Turns[I] - Run->Turns[I - 1]);
				}
				AddInfo(FString::Printf(TEXT("Mouse: %d frames, %.0f degrees, unevenness %.2f"), Run->Turns.Num(), Total, Change / FMath::Max(Total, 1.0)));
				TestTrue(TEXT("The mouse turns the camera"), Total > 10);
				TestTrue(TEXT("The camera turns evenly"), Change < Total * 0.5);
			}
			const double Walked = Walker ? FVector::Dist(Run->WalkedFrom, Walker->GetActorLocation()) / 100 : 0;
			AddInfo(FString::Printf(TEXT("Held W for %.1f seconds: %.1f m"), Waited, Walked));
			TestTrue(TEXT("Holding W walks"), Walked > 2);
			CheckSteps(TEXT("Walking"), 100, 300, 0.25);
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::CapsLock, FModifierKeysState(), 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::CapsLock, FModifierKeysState(), 0, false, 0, 0));
			return Next();
		}
		case 8:
			if (Waited < 3)
			{
				WatchSteps(1.5);
				return false;
			}
			CheckSteps(TEXT("Running after Caps Lock"), 500, 700, 0.1);
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::W, FModifierKeysState(), 0, false, 'W', 'W'));
			return Next();
		case 9:
			if (Waited < 6)
			{
				return false;
			}
			if (const TSharedPtr<SWindow> Window = FGlobalTabmanager::Get()->GetRootWindow())
			{
				Photograph(Window.ToSharedRef(), TEXT("7_play"));
			}
			GEditor->RequestEndPlayMap();
			return Next();
		case 10:
			TestFalse(TEXT("Playing has stopped"), GEditor->IsPlaySessionInProgress());
			TestTrue(TEXT("The planet is still in the level"), bool(TActorIterator<ATerragenPlanet>(World)));
			Run->Tab->RequestCloseTab();
			UEditorLoadingAndSavingUtils::NewBlankMap(false);
			return true;
		}
		return true;
	}));
	return true;
}

#endif

#include "TerragenBuilder.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "DynamicRHI.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "LevelEditorViewport.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "StaticMeshResources.h"
#include "TerragenBiomeFolders.h"
#include "TerragenEditorSettings.h"
#include "TerragenPlanet.h"
#include "TerragenPlanetAsset.h"
#include "TerragenSkyLight.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "Terragen"

TArray<UTerragenBiome*> FTerragenBuilder::GetBiomes(const FTerragenPlanetSettings& Settings, TArray<float>& Shares, TArray<FString>& Notes)
{
	const FString Root = GetDefault<UTerragenEditorSettings>()->BiomeFolder.Path;
	TArray<UTerragenBiome*> Out;
	Shares.Reset();
	const auto Add = [&](UTerragenBiome* Biome, float Share)
	{
		if (Biome && Share > 0 && !Out.Contains(Biome))
		{
			Out.Add(Biome);
			Shares.Add(Share);
		}
	};
	if (Settings.Biomes.Num() > 0)
	{
		for (const FTerragenBiomeShare& Entry : Settings.Biomes)
		{
			UTerragenBiome* Biome = Entry.Biome.LoadSynchronous();
			if (!Biome && !Entry.Biome.IsNull())
			{
				Notes.Add(FString::Printf(TEXT("Biome %s could not be loaded and was left out."), *Entry.Biome.GetAssetName()));
			}
			// Pick up anything added to its folder since last time
			if (Biome && Biome->GetPathName().StartsWith(Root + TEXT("/")))
			{
				Biome = TerragenBiomeFolders::Scan(FPackageName::GetLongPackagePath(Biome->GetPackage()->GetName()), Notes);
			}
			Add(Biome, Entry.Share);
		}
	}
	else
	{
		for (const FString& Folder : TerragenBiomeFolders::Find())
		{
			Add(TerragenBiomeFolders::Scan(Folder, Notes), 1);
		}
	}
	if (Out.IsEmpty() && Settings.Biomes.IsEmpty())
	{
		for (const TSoftObjectPtr<UTerragenBiome>& BuiltIn : GetDefault<UTerragenEditorSettings>()->BuiltInBiomes)
		{
			Add(BuiltIn.LoadSynchronous(), 1);
		}
		Notes.Add(FString::Printf(TEXT("There are no biome folders in %s, so the built-in biomes are used."), *Root));
	}
	return Out;
}

namespace
{
	/** Whether the far detail levels have a material of their own that moves the mesh. Those are pictures that turn to face the camera. */
	bool FacesCamera(const UStaticMesh& Mesh)
	{
		const FStaticMeshRenderData* Render = Mesh.GetRenderData();
		if (!Render || Render->LODResources.Num() < 2)
		{
			return false;
		}
		TSet<int32> CloseUp;
		for (const FStaticMeshSection& Section : Render->LODResources[0].Sections)
		{
			CloseUp.Add(Section.MaterialIndex);
		}
		for (int32 L = 1; L < Render->LODResources.Num(); ++L)
		{
			for (const FStaticMeshSection& Section : Render->LODResources[L].Sections)
			{
				const UMaterialInterface* Material = CloseUp.Contains(Section.MaterialIndex) ? nullptr : Mesh.GetMaterial(Section.MaterialIndex);
				if (Material && Material->GetMaterial() && Material->GetMaterial()->HasVertexPositionOffsetConnected())
				{
					return true;
				}
			}
		}
		return false;
	}
}

void FTerragenBuilder::AddScatter(const UTerragenBiome& Biome, const UTerragenBiome& Source, int32 Index)
{
	const float Overall = Input.Settings.VegetationDensity;
	for (const ETerragenLayer Layer : {ETerragenLayer::Tall, ETerragenLayer::WaistHigh, ETerragenLayer::Rock, ETerragenLayer::GroundCover})
	{
		TArray<const FTerragenScatter*> Entries;
		float Total = 0;
		for (const FTerragenScatter& S : Source.Scatter)
		{
			if (S.bEnabled && S.Layer == Layer && S.Share > 0 && S.Mesh.LoadSynchronous())
			{
				Entries.Add(&S);
				Total += S.Share;
			}
		}
		for (const FTerragenScatter* S : Entries)
		{
			UStaticMesh* Mesh = S->Mesh.Get();
			// A biome that borrows plants can still say no to a layer by setting it to 0
			const float PerSquareMetre = Biome.DensityOf(Layer) <= 0 ? 0 : Source.DensityOf(Layer) / 100 * S->Share / Total * Overall;
			if (PerSquareMetre <= 0)
			{
				continue;
			}
			Meshes.Add(TStrongObjectPtr<UObject>(Mesh));
			FTerragenPlantType Type;
			Type.Mesh = Mesh;
			Type.Biome = Index;
			Type.Layer = Layer;
			Type.MinScale = S->Scale.Min;
			Type.MaxScale = FMath::Max(S->Scale.Max, S->Scale.Min);
			Type.Upright = S->Upright;
			Type.Sink = S->Sink;
			Type.BlockRadius = S->bBlocksWalking ? S->BlockRadius * 100 : 0;
			Type.bCollision = S->bCollision;
			Type.bCastShadow = S->bCastShadow;
			Type.DrawDistance = S->DrawDistance * 100;
			Type.FirstDetailLevel = S->FirstDetailLevel;
			Type.bFacesCamera = FacesCamera(*Mesh);
			Type.PerSquareMetre = PerSquareMetre;
			Type.MaxSlope = S->Slope.Max;
			Type.Clumping = S->Clumping;
			if (Layer == ETerragenLayer::GroundCover)
			{
				GroundCover.Add(Type);
				continue;
			}
			FTerragenGeneratorPlant& Plant = Input.Plants.AddDefaulted_GetRef();
			Plant.Type = Type;
			Plant.Density = PerSquareMetre;
			Plant.Spacing = S->Spacing;
			Plant.Slope = S->Slope;
			Plant.Altitude = S->Altitude;
			Plant.ShoreDistance = S->ShoreDistance;
			Plant.Clumping = S->Clumping;
		}
	}
}

namespace
{
	/** Video memory a texture needs at full size, in bytes. Unreal loads less than this when it is seen from afar. */
	int64 MemoryOf(const UTexture& Texture)
	{
		const UTexture2D* Flat = Cast<UTexture2D>(&Texture);
		if (Flat && Flat->GetPlatformData() && Flat->GetPlatformData()->Mips.Num() > 0)
		{
			return Flat->CalcTextureMemorySizeEnum(TMC_AllMips);
		}
		const int64 Limit = Texture.MaxTextureSize > 0 ? Texture.MaxTextureSize : MAX_int32;
		return FMath::Min(Texture.Source.GetSizeX(), Limit) * FMath::Min(Texture.Source.GetSizeY(), Limit) * 4 / 3;
	}

	FString Number(int32 N) { return FText::AsNumber(N).ToString(); }
}

namespace
{
	/** Follows what these packages use, and what that uses in turn: materials, their parents, material functions and textures. Returns those that are missing. */
	TArray<FString> MissingFiles(TArray<FName> Packages)
	{
		TSet<FName> Seen(Packages);
		TArray<FString> Missing;
		for (int32 I = 0; I < Packages.Num(); ++I)
		{
			const FName User = Packages[I];
			TArray<FName> Uses;
			IAssetRegistry::GetChecked().GetDependencies(User, Uses, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
			for (const FName Use : Uses)
			{
				const FString Name = Use.ToString();
				if (Seen.Contains(Use) || Name.StartsWith(TEXT("/Script/")) || Name.StartsWith(TEXT("/Engine/")))
				{
					continue;
				}
				Seen.Add(Use);
				if (TerragenBiomeFolders::Loads(Name))
				{
					Packages.Add(Use);
				}
				else
				{
					Missing.Add(FString::Printf(TEXT("%s (used by %s)"), *Name, *FPackageName::GetShortName(User)));
				}
			}
		}
		return Missing;
	}
}

void FTerragenBuilder::CheckFiles()
{
	TArray<FName> Packages;
	for (const TStrongObjectPtr<UObject>& Mesh : Meshes)
	{
		Packages.Add(Mesh->GetPackage()->GetFName());
	}
	for (const TStrongObjectPtr<UTerragenBiome>& Biome : Biomes)
	{
		for (const FTerragenSurface* Surface : {&Biome->Ground, &Biome->Cliff, &Biome->Shore})
		{
			if (Surface->BaseColor.IsNull() && !Surface->Material.IsNull())
			{
				Packages.Add(FName(Surface->Material.GetLongPackageName()));
			}
		}
	}
	TArray<FString> Missing = MissingFiles(Packages);
	if (Missing.Num() > 0)
	{
		const int32 More = Missing.Num() - 5;
		Missing.SetNum(FMath::Min(Missing.Num(), 5));
		Warnings.Add(FString::Printf(TEXT("Files that are missing or were saved by a newer Unreal: %s%s. Whatever needs them may look plain grey. Copy them in, or turn on the plugin they belong to."), *FString::Join(Missing, TEXT(", ")), More > 0 ? *FString::Printf(TEXT(" and %d more"), More) : TEXT("")));
	}
}

void FTerragenBuilder::CheckMaterials()
{
	TSet<UMaterialInterface*> Materials;
	for (const TStrongObjectPtr<UObject>& Mesh : Meshes)
	{
		for (const FStaticMaterial& Slot : CastChecked<UStaticMesh>(Mesh.Get())->GetStaticMaterials())
		{
			Materials.Add(Slot.MaterialInterface);
		}
	}
	TArray<UPackage*> Changed;
	TArray<FString> Names;
	for (UMaterialInterface* Material : Materials)
	{
		// Saving a material while something it uses is missing would lose that link for good, even once the file is back
		if (!Material || !MissingFiles({Material->GetPackage()->GetFName()}).IsEmpty())
		{
			continue;
		}
		// Depending on the engine version, the setting is kept in the material itself or in one of its parents
		TArray<UPackage*> Unchanged;
		for (UMaterialInterface* M = Material; M; M = M->IsA<UMaterialInstance>() ? CastChecked<UMaterialInstance>(M)->Parent.Get() : nullptr)
		{
			if (!M->GetPackage()->IsDirty())
			{
				Unchanged.Add(M->GetPackage());
			}
		}
		Material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
		for (UPackage* Package : Unchanged)
		{
			if (Package->IsDirty() && !Changed.Contains(Package))
			{
				Changed.Add(Package);
				Names.Add(FPackageName::GetShortName(Package));
			}
		}
	}
	if (Changed.Num() > 0)
	{
		const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(Changed, false);
		Notes.Add(FString::Printf(TEXT("Turned on Used with Instanced Static Meshes in %s, so the plants and rocks that use them can be scattered.%s"), *FString::Join(Names, TEXT(", ")), bSaved ? TEXT("") : TEXT(" Some could not be saved; are the files read-only?")));
	}
}

void FTerragenBuilder::CheckMeshes()
{
	int32 WithNanite = 0;
	TSet<const UStaticMesh*> Seen;
	TSet<const UTexture*> SeenTextures;
	TArray<FString> Heavy, OneLevel;
	double Total = 0;
	for (int32 B = 0; B < Biomes.Num(); ++B)
	{
		TSet<const UStaticMesh*> Used;
		TSet<const UTexture*> Textures;
		const auto Check = [&](const FTerragenPlantType& Type)
		{
			if (Type.Biome != B)
			{
				return;
			}
			Used.Add(Type.Mesh);
			Textures.Append(TerragenBiomeFolders::TexturesOf(*Type.Mesh));
			bool bSeen;
			Seen.Add(Type.Mesh, &bSeen);
			WithNanite += !bSeen && Type.Mesh->IsNaniteEnabled();
			const FStaticMeshRenderData* Render = Type.Mesh->GetRenderData();
			if (bSeen || !Render || !Render->LODResources.IsValidIndex(Type.FirstDetailLevel))
			{
				return;
			}
			const int32 Triangles = Render->LODResources[Type.FirstDetailLevel].GetNumTriangles();
			if (Triangles > TerragenBiomeFolders::TriangleLimit(Type.Layer) * 2)
			{
				Heavy.Add(FString::Printf(TEXT("%s (%s)"), *Type.Mesh->GetName(), *Number(Triangles)));
			}
			if (Render->LODResources.Num() == Type.FirstDetailLevel + 1 && Triangles > 1500 && Type.DrawDistance > 8000)
			{
				OneLevel.Add(Type.Mesh->GetName());
			}
		};
		for (const FTerragenGeneratorPlant& Plant : Input.Plants) { Check(Plant.Type); }
		for (const FTerragenPlantType& Type : GroundCover) { Check(Type); }
		double Megabytes = 0;
		for (const UTexture* Texture : Textures)
		{
			const double M = MemoryOf(*Texture) / 1048576.0;
			Megabytes += M;
			bool bSeen;
			SeenTextures.Add(Texture, &bSeen);
			Total += bSeen ? 0 : M;
		}
		Facts.Add(FString::Printf(TEXT("%s: %d meshes with %d textures, at most %.0f MB of video memory"), *Input.Biomes[B].Name, Used.Num(), Textures.Num(), Megabytes));
	}
	if (Heavy.Num() > 0)
	{
		Warnings.Add(FString::Printf(TEXT("Heavy close up, in triangles: %s. Try to stay under %s for a tree, %s for a bush or rock and %s for ground cover. Detail levels can be added in the Static Mesh editor."), *FString::Join(Heavy, TEXT(", ")),
			*Number(TerragenBiomeFolders::TriangleLimit(ETerragenLayer::Tall)), *Number(TerragenBiomeFolders::TriangleLimit(ETerragenLayer::Rock)), *Number(TerragenBiomeFolders::TriangleLimit(ETerragenLayer::GroundCover))));
	}
	if (OneLevel.Num() > 0)
	{
		Warnings.Add(FString::Printf(TEXT("As heavy far away as close up: %s. Adding detail levels in the Static Mesh editor makes the planet run faster."), *FString::Join(OneLevel, TEXT(", "))));
	}
	const IConsoleVariable* Nanite = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite"));
	if (WithNanite > 0 && Nanite && Nanite->GetInt() != 0)
	{
		Notes.Add(FString::Printf(TEXT("%d meshes have Nanite. Terragen draws them without it, because that is much faster for leaves, but Unreal still spends a few milliseconds per frame on Nanite once such a mesh is loaded. If nothing else in your game needs Nanite, add r.Nanite=0 under [SystemSettings] in Config/DefaultEngine.ini."), WithNanite));
	}
	if (Total > 800)
	{
		Warnings.Add(FString::Printf(TEXT("Plants and rocks may need up to %.0f MB of video memory for textures. On a 4 GB card, lower Maximum Texture Size on the largest ones."), Total));
	}
	FTextureMemoryStats Card;
	RHIGetTextureMemoryStats(Card);
	const auto Is = [](const TCHAR* Name, int32 Value)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable && Variable->GetInt() == Value;
	};
	const FString Advice = AboutSettings(Card.DedicatedVideoMemory / 1073741824.0, Is(TEXT("r.DynamicGlobalIlluminationMethod"), 1), Is(TEXT("r.Shadow.Virtual.Enable"), 1));
	if (!Advice.IsEmpty())
	{
		Warnings.Add(Advice);
	}
}

FString FTerragenBuilder::AboutSettings(double CardGigabytes, bool bLumen, bool bVirtualShadows)
{
	TArray<FString> Heavy;
	if (bLumen)
	{
		Heavy.Add(TEXT("Lumen"));
	}
	if (bVirtualShadows)
	{
		Heavy.Add(TEXT("virtual shadow maps"));
	}
	if (Heavy.IsEmpty() || CardGigabytes <= 0 || CardGigabytes > 7)
	{
		return FString();
	}
	return FString::Printf(TEXT("This project uses %s. Unreal turns that on in every new project, but it is slow on a graphics card with %.0f GB, and Unreal can crash when big assets fill the card's memory. The user guide, under Making it run fast, says what to change."), *FString::Join(Heavy, TEXT(" and ")), CardGigabytes);
}

bool FTerragenBuilder::Prepare(const FTerragenPlanetSettings& Settings)
{
	Input.Settings = Settings;
	TArray<float> Shares;
	const TArray<UTerragenBiome*> Found = GetBiomes(Settings, Shares, Notes);
	if (Found.IsEmpty())
	{
		Problems.Add(Settings.Biomes.IsEmpty() ? TEXT("No biomes were found, and the built-in ones are missing. Reinstall the plugin's Content folder.")
			: TEXT("None of the biomes in the list can be used. Choose others with a Share above 0, or empty the list to use every biome folder."));
		return false;
	}
	for (int32 I = 0; I < Found.Num(); ++I)
	{
		UTerragenBiome& Biome = *Found[I];
		Biomes.Add(TStrongObjectPtr<UTerragenBiome>(&Biome));
		FTerragenGeneratorBiome& B = Input.Biomes.AddDefaulted_GetRef();
		B.Name = Biome.DisplayName.IsEmpty() ? Biome.GetName() : Biome.DisplayName.ToString();
		B.Share = Shares[I];
		B.Temperature = Biome.Temperature;
		B.Moisture = Biome.Moisture;
		B.WalkingEffort = Biome.WalkingEffort;

		// Built-in parts stand in for anything the folder lacks
		const UTerragenBiome* StandIn = TerragenBiomeFolders::BestBuiltIn(Biome.GetName());
		const auto Surface = [&](FTerragenSurface UTerragenBiome::* Part, const TCHAR* Kind)
		{
			const bool bOwn = (Biome.*Part).HasSource() || !StandIn;
			return Baker.Add(bOwn ? Biome.*Part : StandIn->*Part, B.Name + TEXT(" ") + Kind);
		};
		B.Slices[0] = Surface(&UTerragenBiome::Ground, TEXT("ground"));
		B.Slices[1] = Surface(&UTerragenBiome::Cliff, TEXT("cliff"));
		B.Slices[2] = Surface(&UTerragenBiome::Shore, TEXT("shore"));

		const bool bBorrow = Biome.Scatter.IsEmpty() && StandIn && StandIn != &Biome;
		if (bBorrow)
		{
			Notes.Add(FString::Printf(TEXT("%s has no meshes yet, so it borrows plants from the built-in %s."), *B.Name, *StandIn->DisplayName.ToString()));
		}
		AddScatter(Biome, bBorrow ? *StandIn : Biome, I);

		TArray<FString> Missing;
		const TPair<ETerragenLayer, const TCHAR*> Layers[] = {{ETerragenLayer::Tall, TEXT("trees")}, {ETerragenLayer::WaistHigh, TEXT("bushes")}, {ETerragenLayer::Rock, TEXT("rocks")}, {ETerragenLayer::GroundCover, TEXT("ground cover")}};
		for (const auto& Layer : Layers)
		{
			if (!bBorrow && Biome.DensityOf(Layer.Key) > 0 && !Biome.Scatter.ContainsByPredicate([&Layer](const FTerragenScatter& S) { return S.bEnabled && S.Layer == Layer.Key; }))
			{
				Missing.Add(Layer.Value);
			}
		}
		if (Missing.Num() > 0)
		{
			Notes.Add(FString::Printf(TEXT("%s has no %s of its own, so it has none."), *B.Name, *FString::Join(Missing, TEXT(" or "))));
		}
	}
	if (Baker.Num() > 255)
	{
		Problems.Add(TEXT("There are more than 255 different ground surfaces."));
	}
	CheckFiles();
	CheckMaterials();
	CheckMeshes();
	return Problems.IsEmpty();
}

void FTerragenBuilder::Generate(FTerragenProgress Progress)
{
	if (Problems.IsEmpty())
	{
		Result = TerragenGenerator::Run(Input, Progress);
	}
}

namespace
{
	FString PlanetPackage(const FString& Name)
	{
		return GetDefault<UTerragenEditorSettings>()->PlanetFolder.Path / Name;
	}

	/** The asset to replace, if there is one. False if the name belongs to something that must not be replaced. */
	template<typename T>
	bool FindOld(const FString& Package, const TCHAR* Kind, T*& Old, FString& Problem)
	{
		const bool bThere = TerragenBiomeFolders::IsThere(Package);
		Old = bThere ? LoadObject<T>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package)), nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
		if (bThere && !Old)
		{
			Problem = FString::Printf(TEXT("There is already a file called %s, and it is not a %s that this Unreal can read. Choose another name."), *Package, Kind);
			return false;
		}
		return true;
	}
}

bool FTerragenBuilder::CanSaveAs(const FString& Name, FString& Problem)
{
	const FString Package = PlanetPackage(Name);
	FText Reason;
	if (!FPackageName::IsValidLongPackageName(Package, false, &Reason))
	{
		Problem = Reason.ToString();
		return false;
	}
	UTerragenPlanetAsset* Old = nullptr;
	return FindOld(Package, TEXT("planet"), Old, Problem);
}

UTerragenPlanetPreset* FTerragenBuilder::SavePreset(const FTerragenPlanetSettings& Settings, const FString& PackageName, FString& Problem)
{
	UTerragenPlanetPreset* Preset = nullptr;
	if (!FindOld(PackageName, TEXT("preset"), Preset, Problem))
	{
		return nullptr;
	}
	if (!Preset)
	{
		Preset = NewObject<UTerragenPlanetPreset>(CreatePackage(*PackageName), *FPackageName::GetShortName(PackageName), RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(Preset);
	}
	Preset->Settings = Settings;
	if (!TerragenBiomeFolders::Save(Preset))
	{
		Problem = FString::Printf(TEXT("%s could not be saved."), *PackageName);
		return nullptr;
	}
	return Preset;
}

UTerragenPlanetAsset* FTerragenBuilder::Finish(const FString& Name)
{
	if (!Result.Data)
	{
		return nullptr;
	}
	const FString PackageName = PlanetPackage(Name);
	FString Problem;
	UTerragenPlanetAsset* Planet = nullptr;
	if (!CanSaveAs(Name, Problem) || !FindOld(PackageName, TEXT("planet"), Planet, Problem))
	{
		Problems.Add(Problem);
		return nullptr;
	}
	UPackage* Package = CreatePackage(*PackageName);
	if (!Planet)
	{
		Planet = NewObject<UTerragenPlanetAsset>(Package, *Name, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Planet);
	}

	// Keep everything the planet needs inside its own file
	const auto Inner = [Planet]<typename T>(TObjectPtr<T>& Slot, const TCHAR* InnerName)
	{
		if (!Slot || Slot->GetOuter() != Planet)
		{
			Slot = NewObject<T>(Planet, InnerName, RF_Public);
		}
		return Slot.Get();
	};
	Planet->Settings = Input.Settings;
	Planet->MadeWithVersion = IPluginManager::Get().FindPlugin(TEXT("Terragen"))->GetDescriptor().VersionName;
	Planet->ContentHash = FString::Printf(TEXT("%016llX"), Result.Data->ComputeHash());
	Planet->Biomes.Reset();
	for (const TStrongObjectPtr<UTerragenBiome>& Biome : Biomes)
	{
		Planet->Biomes.Add(Biome.Get());
	}
	Planet->PlantTypes.Reset();
	for (const FTerragenGeneratorPlant& Plant : Input.Plants)
	{
		Planet->PlantTypes.Add(Plant.Type);
	}
	Planet->GroundCoverTypes = GroundCover;
	Planet->SurfaceTileSizes = Baker.GetTileSizes();

	UTexture2DArray* Colors = Inner(Planet->SurfaceColors, TEXT("SurfaceColors"));
	UTexture2DArray* Normals = Inner(Planet->SurfaceNormals, TEXT("SurfaceNormals"));
	Baker.Bake(*Colors, *Normals, Input.Settings.SurfaceTextureSize, Notes);
	FTextureCompilingManager::Get().FinishCompilation({Colors, Normals});

	const UTerragenEditorSettings* Defaults = GetDefault<UTerragenEditorSettings>();
	if (UMaterialInterface* Parent = Defaults->GroundMaterial.LoadSynchronous())
	{
		UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(Planet->GroundMaterial);
		if (!Material || Material->GetOuter() != Planet)
		{
			Material = NewObject<UMaterialInstanceConstant>(Planet, TEXT("GroundMaterial"), RF_Public);
			Planet->GroundMaterial = Material;
		}
		Material->SetParentEditorOnly(Parent);
		Material->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("SurfaceColors")), Colors);
		Material->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("SurfaceNormals")), Normals);
		Material->PostEditChange();
	}
	else
	{
		Notes.Add(TEXT("The ground material is missing. Check Project Settings > Plugins > Terragen."));
	}
	if (!Planet->WaterMaterial)
	{
		Planet->WaterMaterial = Defaults->WaterMaterial.LoadSynchronous();
	}

	// ---- A few numbers people with small graphics cards will want
	const int32 Size = Colors->Source.GetSizeX();
	Facts.Add(FString::Printf(TEXT("Ground textures: %d surfaces at %d pixels, %.0f MB of video memory"), Baker.Num(), Size, Baker.Num() * 2.0 * Size * Size * 4 / 3 / 1048576));
	Planet->SetData(Result.Data);
	Planet->Report = GetReport();
	if (!TerragenBiomeFolders::Save(Planet))
	{
		Problems.Add(FString::Printf(TEXT("%s could not be saved. Is the file read-only?"), *PackageName));
	}
	return Planet;
}

FString FTerragenBuilder::GetReport() const
{
	FString Out;
	const auto Section = [&Out](const TCHAR* Title, std::initializer_list<const TArray<FString>*> Lists)
	{
		bool bFirst = true;
		for (const TArray<FString>* List : Lists)
		{
			for (const FString& Line : *List)
			{
				if (bFirst)
				{
					Out += (Out.IsEmpty() ? TEXT("") : TEXT("\n")) + FString(Title) + TEXT("\n");
					bFirst = false;
				}
				Out += TEXT("  ") + Line + TEXT("\n");
			}
		}
	};
	Section(TEXT("Problems"), {&Problems, &Result.Errors});
	Section(TEXT("Warnings"), {&Result.Warnings, &Warnings});
	Section(TEXT("Planet"), {&Result.Facts, &Facts});
	Section(TEXT("Notes"), {&Notes});
	return Out;
}

UTerragenPlanetAsset* FTerragenBuilder::Build(const FTerragenPlanetSettings& Settings, const FString& Name, FTerragenProgress Progress, FString& OutReport)
{
	FTerragenBuilder Builder;
	UTerragenPlanetAsset* Planet = nullptr;
	FString Problem;
	if (!CanSaveAs(Name, Problem))
	{
		Builder.Problems.Add(Problem);
		OutReport = Builder.GetReport();
		return nullptr;
	}
	if (Builder.Prepare(Settings))
	{
		Builder.Generate(Progress);
		Planet = Builder.Finish(Name);
	}
	OutReport = Builder.GetReport();
	return Planet;
}

namespace
{
	/** Direction of a dry, open, level spot */
	FVector FindLanding(const FTerragenPlanetData& Data)
	{
		const FTerragenGrid& Grid = Data.Grid;
		FVector Best = FVector::UpVector;
		float BestScore = -MAX_flt;
		for (uint32 Try = 0; Try < 4000; ++Try)
		{
			const int32 Cell = int32(TerragenHash::Of(Try, 99) % uint32(Grid.NumCells()));
			int32 F, X, Y;
			Grid.SplitCell(Cell, F, X, Y);
			const FVector Dir = Grid.CellDir(F, X, Y);
			const FTerragenHit Here = Data.Sample(Dir);
			const FTerragenWalkChunk& Chunk = *Data.Walk[Grid.LeafOfCell(F, X, Y)];
			if (Here.bNearWater || Chunk.Region[((Y & 63) << 6) + (X & 63)] != 1)
			{
				continue;
			}
			float Score = 0;
			const FVector Side = FVector::CrossProduct(Dir, FMath::Abs(Dir.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector).GetSafeNormal(), Ahead = Dir ^ Side;
			for (int32 K = 0; K < 16; ++K)
			{
				const double Angle = K * UE_DOUBLE_PI / 8, Reach = K % 2 ? 600 : 1500;
				const FTerragenHit Near = Data.Sample((Dir * Grid.Radius + (Side * FMath::Cos(Angle) + Ahead * FMath::Sin(Angle)) * Reach).GetSafeNormal());
				Score -= FMath::Abs(Near.Altitude - Here.Altitude) + (Near.bWater ? 300 : 0);
			}
			if (Score > BestScore)
			{
				BestScore = Score;
				Best = Dir;
			}
		}
		return Best;
	}
}

ATerragenPlanet* FTerragenBuilder::Place(UTerragenPlanetAsset* Planet, UWorld* World)
{
	if (!Planet || !World || !Planet->GetData())
	{
		return nullptr;
	}
	for (TActorIterator<ATerragenPlanet> It(World); It; ++It)
	{
		if (It->Planet == Planet)
		{
			return *It;
		}
	}

	const FTerragenPlanetData& Data = *Planet->GetData();
	const FVector Best = FindLanding(Data);
	const FQuat Turn = FQuat::FindBetweenNormals(Best, FVector::UpVector);
	const double Down = Data.Grid.Radius + Data.Sample(Best).Altitude;

	const FScopedTransaction Transaction(LOCTEXT("PlacePlanet", "Place Planet"));
	World->GetCurrentLevel()->Modify();
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags = RF_Transactional;
	Spawn.OverrideLevel = World->GetCurrentLevel();
	ATerragenPlanet* Actor = World->SpawnActor<ATerragenPlanet>(ATerragenPlanet::StaticClass(), FTransform(Turn, FVector(0, 0, -Down)), Spawn);
	if (Actor)
	{
		Actor->SetActorLabel(Planet->GetName());
		Actor->Planet = Planet;
		Actor->PostEditChange();
	}
	return Actor;
}

void FTerragenBuilder::SetPlayerStart(const ATerragenPlanet& Planet)
{
	const auto Data = Planet.GetData();
	UWorld* World = Planet.GetWorld();
	if (!Data || !World)
	{
		return;
	}
	const FName Ours(TEXT("Terragen"));
	APlayerStart* Start = nullptr;
	bool bAny = false;
	for (TActorIterator<APlayerStart> It(World); It; ++It)
	{
		bAny = true;
		if (UTerragenSubsystem::FindPlanetAt(World, It->GetActorLocation()) != &Planet)
		{
			continue;
		}
		const FTerragenSurfaceSample Ground = Planet.SampleSurface(It->GetActorLocation());
		const double Above = (It->GetActorLocation() - Ground.Position) | Ground.Up;
		if (It->ActorHasTag(Ours))
		{
			Start = Above < 50 || Above > 1000 || Ground.WaterDepth > 0 ? *It : Start;
		}
		else if (Above < 0)
		{
			Warnings.Add(FString::Printf(TEXT("%s is under the ground, so anyone who starts there falls through. Move it up."), *It->GetActorLabel()));
		}
	}
	if (bAny && !Start)
	{
		return;
	}

	const FVector Dir = FindLanding(*Data);
	const FTransform& Turn = Planet.GetActorTransform();
	const FVector Spot = Turn.TransformPosition(Dir * (Data->Grid.Radius + Data->Sample(Dir).Altitude + 120));
	const FRotator Upright = FQuat::FindBetweenNormals(FVector::UpVector, Turn.TransformVector(Dir)).Rotator();
	const FScopedTransaction Transaction(LOCTEXT("PlaceStart", "Place Player Start"));
	if (Start)
	{
		Start->Modify();
		Start->SetActorLocationAndRotation(Spot, Upright);
		Notes.Add(TEXT("Moved the Player Start, because the land under it changed."));
		return;
	}
	World->GetCurrentLevel()->Modify();
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags = RF_Transactional;
	Spawn.OverrideLevel = World->GetCurrentLevel();
	if (APlayerStart* New = World->SpawnActor<APlayerStart>(Spot, Upright, Spawn))
	{
		New->Tags.Add(Ours);
		Notes.Add(TEXT("Added a Player Start, so that Play puts you on the ground."));
	}
}

void FTerragenBuilder::RaiseCameras(const ATerragenPlanet& Planet)
{
	for (FLevelEditorViewportClient* View : GEditor->GetLevelViewportClients())
	{
		const FTerragenSurfaceSample Ground = Planet.SampleSurface(View->GetViewLocation());
		const double Above = (View->GetViewLocation() - Ground.Position) | Ground.Up;
		if (!View->IsPerspective() || !Ground.bValid || Above > Ground.WaterDepth + 150)
		{
			continue;
		}
		const FVector Ahead = FVector::VectorPlaneProject(View->GetViewRotation().Vector(), Ground.Up).GetSafeNormal();
		View->SetViewLocation(Ground.Position + Ground.Up * (Ground.WaterDepth + 800));
		View->SetViewRotation((Ahead - Ground.Up * 0.25).Rotation());
	}
}

bool FTerragenBuilder::AddSunAndSky(const ATerragenPlanet& Planet)
{
	UWorld* World = Planet.GetWorld();
	if (!World || !Planet.HasPlanet() || TActorIterator<ADirectionalLight>(World))
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("AddSky", "Add Sun and Sky"));
	World->GetCurrentLevel()->Modify();
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags = RF_Transactional;
	Spawn.OverrideLevel = World->GetCurrentLevel();
	const auto Finish = [](AActor* Actor)
	{
		Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		Actor->MarkComponentsRenderStateDirty();
	};

	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-42, 35, 0), Spawn);
	UDirectionalLightComponent* Light = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
	Finish(Sun);
	// The air takes away most of the blue, so this ends up a little warmer than white on the ground
	Light->SetIntensity(9.6f);
	Light->SetLightColor(FLinearColor(0.884f, 0.914f, 1));
	Light->SetAtmosphereSunLight(true);
	// Otherwise Unreal dims the sun by its height above the top of the planet, and the underside never sees daylight
	Light->bPerPixelAtmosphereTransmittance = true;
	// The horizon is close, so shadows can stay sharp and cheap
	Light->SetDynamicShadowDistanceMovableLight(8000);
	Light->SetDynamicShadowCascades(2);
	Light->SetCascadeDistributionExponent(3);
	Light->MarkRenderStateDirty();

	// Air that wraps right around the planet. It is far denser than real air, because there is so little of it.
	ASkyAtmosphere* Sky = World->SpawnActor<ASkyAtmosphere>(Planet.GetActorLocation(), FRotator::ZeroRotator, Spawn);
	USkyAtmosphereComponent* Air = Sky->GetComponent();
	const float RadiusKm = float(Planet.GetSeaLevelRadius() / 100000), Thickness = RadiusKm * 0.26f;
	Air->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
	Air->SetBottomRadius(RadiusKm * 0.97f);
	Air->SetAtmosphereHeight(Thickness * 9);
	Air->SetGroundAlbedo(FColor(120, 118, 100));
	Air->SetRayleighExponentialDistribution(Thickness);
	Air->SetRayleighScatteringScale(0.0331f * 8 / Thickness);
	Air->SetMieExponentialDistribution(Thickness * 0.5f);
	Air->SetMieScatteringScale(0.004f * 1.2f / (Thickness * 0.5f) * 14);
	Air->SetMieAbsorptionScale(0.0004f);
	Air->SetMieAnisotropy(0.55f);
	Air->SetOtherAbsorptionScale(0);
	Air->SetSkyLuminanceFactor(FLinearColor(3.4f, 2.5f, 1.6f));
	Finish(Sky);

	ATerragenSkyLight* Glow = World->SpawnActor<ATerragenSkyLight>(FVector(0, 0, 300), FRotator::ZeroRotator, Spawn);
	Glow->GetLightComponent()->SetIntensity(1.6f);

	// Without a fixed exposure, Unreal brightens every view until pale ground and leaves wash out
	APostProcessVolume* Exposure = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	Exposure->SetActorLabel(TEXT("Exposure"));
	Exposure->SetIsSpatiallyLoaded(false);
	Exposure->bUnbound = true;
	FPostProcessSettings& Look = Exposure->Settings;
	Look.bOverride_AutoExposureMinBrightness = Look.bOverride_AutoExposureMaxBrightness = Look.bOverride_AutoExposureBias = true;
	Look.AutoExposureMinBrightness = Look.AutoExposureMaxBrightness = 1;
	Look.AutoExposureBias = 0.4f;
	return true;
}

#undef LOCTEXT_NAMESPACE

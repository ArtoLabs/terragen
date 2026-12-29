#include "TerragenBiomeFolders.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstance.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"
#include "TerragenBiome.h"
#include "TerragenEditorSettings.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "Terragen"

namespace
{
	// ------------------------------------------------------------ Names

	/** "SM_OldOak_01b" becomes old, oak, b */
	TArray<FString> WordsOf(const FString& Name)
	{
		TArray<FString> Out;
		FString Word;
		for (int32 I = 0; I <= Name.Len(); ++I)
		{
			const TCHAR C = I < Name.Len() ? Name[I] : TEXT('_');
			const bool bNewWord = FChar::IsUpper(C) && I > 0 && FChar::IsLower(Name[I - 1]);
			if ((bNewWord || !FChar::IsAlpha(C)) && !Word.IsEmpty())
			{
				Out.Add(Word.ToLower());
				Word.Reset();
			}
			if (FChar::IsAlpha(C))
			{
				Word.AppendChar(C);
			}
		}
		return Out;
	}

	/** Short keywords must be whole words. Long ones may be part of one, as in "lingonberry". */
	bool Mentions(const TArray<FString>& Words, std::initializer_list<const TCHAR*> Keywords)
	{
		for (const FString& Word : Words)
		{
			for (const TCHAR* Keyword : Keywords)
			{
				const FString K(Keyword);
				if (Word == K || Word == K + TEXT("s") || Word == K + TEXT("es") || (K.Len() >= 5 && Word.Contains(K)))
				{
					return true;
				}
			}
		}
		return false;
	}

	/** Flat pictures of plants, collision shapes and the like, which come along in many packs */
	bool IsStandIn(const FString& Name)
	{
		return Mentions(WordsOf(Name), {TEXT("billboard"), TEXT("impostor"), TEXT("imposter"), TEXT("collision"), TEXT("proxy"), TEXT("decal"), TEXT("atlas")});
	}

	/** The subfolder an asset was sorted into by hand, if any. The one nearest to the asset wins. */
	FString SortedInto(const FString& Folder, const FString& PackagePath)
	{
		TArray<FString> Parts;
		PackagePath.RightChop(Folder.Len()).ParseIntoArray(Parts, TEXT("/"));
		for (int32 I = Parts.Num() - 1; I >= 0; --I)
		{
			const FString P = Parts[I].ToLower().Replace(TEXT(" "), TEXT("")).Replace(TEXT("_"), TEXT(""));
			if (P == TEXT("ground") || P == TEXT("cliff") || P == TEXT("shore")) { return P; }
			if (P == TEXT("cliffs")) { return TEXT("cliff"); }
			if (P == TEXT("shores")) { return TEXT("shore"); }
			if (P == TEXT("tree") || P == TEXT("trees")) { return TEXT("trees"); }
			if (P == TEXT("bush") || P == TEXT("bushes")) { return TEXT("bushes"); }
			if (P == TEXT("rock") || P == TEXT("rocks")) { return TEXT("rocks"); }
			if (P == TEXT("groundcover") || P == TEXT("grass")) { return TEXT("groundcover"); }
		}
		return FString();
	}

	// ------------------------------------------------------------ Meshes

	struct FMeshFacts
	{
		/** In metres. */
		float Height = 1;
		float Width = 1;
		/** Radius of the whole lower part, in metres. */
		float Foot = 0.3f;
		/** Radius where it is narrowest near the ground, in metres. For a tree with low branches, this is still the trunk. */
		float Trunk = 0.3f;
		int32 Triangles = 0;
		int32 FirstDetailLevel = 0;
		bool bLeafy = false;
		bool bHasCollision = false;
	};

	FMeshFacts Measure(const UStaticMesh& Mesh)
	{
		FMeshFacts Out;
		const FBox Box = Mesh.GetBoundingBox();
		Out.Height = float(Box.GetSize().Z / 100);
		Out.Width = float((Box.GetSize().X + Box.GetSize().Y) / 200);
		Out.bHasCollision = Mesh.GetBodySetup() && Mesh.GetBodySetup()->AggGeom.GetElementCount() > 0;
		for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
		{
			const UMaterialInterface* M = Slot.MaterialInterface;
			Out.bLeafy |= M && (M->GetBlendMode() == BLEND_Masked || M->IsTwoSided() || M->GetShadingModels().HasShadingModel(MSM_TwoSidedFoliage));
		}
		const FStaticMeshRenderData* Render = Mesh.GetRenderData();
		if (Render && Render->LODResources.Num() > 0)
		{
			Out.Triangles = Render->LODResources[0].GetNumTriangles();
			const FPositionVertexBuffer& Verts = Render->LODResources[0].VertexBuffers.PositionVertexBuffer;
			// The distance from their middle that takes in this share of the vertices between two heights, in metres. 0 if there are too few to tell.
			const auto Radius = [&](double From, double To, double Most)
			{
				TArray<FVector2D> Points;
				FVector2D Middle = FVector2D::ZeroVector;
				for (uint32 V = 0; V < Verts.GetNumVertices(); ++V)
				{
					const FVector P(Verts.VertexPosition(V));
					if (P.Z >= Box.Min.Z + From && P.Z <= Box.Min.Z + To)
					{
						Points.Add(FVector2D(P));
						Middle += FVector2D(P);
					}
				}
				if (Points.Num() < 3)
				{
					return 0.f;
				}
				TArray<double> Distances;
				for (const FVector2D& P : Points)
				{
					Distances.Add((P - Middle / Points.Num()).Size());
				}
				Distances.Sort();
				return float(Distances[int32(Distances.Num() * Most)] / 100);
			};
			const double Low = FMath::Min(Box.GetSize().Z * 0.05, 20.0), High = FMath::Min(Box.GetSize().Z * 0.3, 150.0);
			const float Foot = Radius(Low, High, 0.6);
			Out.Foot = Foot > 0 ? Foot : Out.Foot;
			Out.Trunk = Out.Foot;
			for (int32 Slice = 0; Slice < 4; ++Slice)
			{
				const float Narrow = Radius(High * Slice / 4, High * (Slice + 1) / 4, 0.25);
				Out.Trunk = Narrow > 0.03f ? FMath::Min(Out.Trunk, Narrow) : Out.Trunk;
			}
		}
		return Out;
	}

	ETerragenLayer Classify(const FString& Name, const FString& Sorted, const FMeshFacts& Facts)
	{
		if (Sorted == TEXT("trees")) { return ETerragenLayer::Tall; }
		if (Sorted == TEXT("bushes")) { return ETerragenLayer::WaistHigh; }
		if (Sorted == TEXT("rocks")) { return ETerragenLayer::Rock; }
		if (Sorted == TEXT("groundcover")) { return ETerragenLayer::GroundCover; }
		const TArray<FString> Words = WordsOf(Name);
		if (Mentions(Words, {TEXT("stump"), TEXT("log"), TEXT("trunk"), TEXT("branch"), TEXT("root"), TEXT("deadwood"), TEXT("driftwood")}))
		{
			return Facts.Height > 0.25f ? ETerragenLayer::Rock : ETerragenLayer::GroundCover;
		}
		if (Mentions(Words, {TEXT("grass"), TEXT("clover"), TEXT("flower"), TEXT("weed"), TEXT("moss"), TEXT("ivy"), TEXT("leaf"), TEXT("leave"), TEXT("twig"), TEXT("needle"), TEXT("cone"), TEXT("pebble"), TEXT("mushroom"), TEXT("fern"), TEXT("herb"), TEXT("nettle"), TEXT("reed"), TEXT("daisy"), TEXT("dandelion")}))
		{
			return Facts.Height > 1 ? ETerragenLayer::WaistHigh : ETerragenLayer::GroundCover;
		}
		if (Mentions(Words, {TEXT("rock"), TEXT("stone"), TEXT("boulder"), TEXT("cliff"), TEXT("crag"), TEXT("slab"), TEXT("gravel"), TEXT("granite")}))
		{
			return FMath::Max(Facts.Height, Facts.Width) < 0.25f ? ETerragenLayer::GroundCover : ETerragenLayer::Rock;
		}
		if (Mentions(Words, {TEXT("bush"), TEXT("shrub"), TEXT("hedge"), TEXT("juniper"), TEXT("berry"), TEXT("heather"), TEXT("sapling"), TEXT("bramble"), TEXT("gorse")}))
		{
			return Facts.Height > 3.5f ? ETerragenLayer::Tall : Facts.Height < 0.45f ? ETerragenLayer::GroundCover : ETerragenLayer::WaistHigh;
		}
		if (Mentions(Words, {TEXT("tree"), TEXT("alder"), TEXT("beech"), TEXT("birch"), TEXT("oak"), TEXT("pine"), TEXT("fir"), TEXT("spruce"), TEXT("maple"), TEXT("hornbeam"), TEXT("ash"), TEXT("willow"), TEXT("palm"), TEXT("cedar"), TEXT("larch"), TEXT("aspen"), TEXT("poplar"), TEXT("elm"), TEXT("linden"), TEXT("cypress"), TEXT("sycamore"), TEXT("chestnut"), TEXT("cherry"), TEXT("apple")}))
		{
			return Facts.Height < 0.45f ? ETerragenLayer::GroundCover : Facts.Height < 1.8f ? ETerragenLayer::WaistHigh : ETerragenLayer::Tall;
		}
		// Nothing in the name helps, so go by shape. Rocks are squat and wide where they stand; plants grow from a stalk.
		if (!Facts.bLeafy && Facts.Height < Facts.Width * 1.8f && Facts.Foot > Facts.Width * 0.17f)
		{
			return FMath::Max(Facts.Height, Facts.Width) < 0.3f ? ETerragenLayer::GroundCover : ETerragenLayer::Rock;
		}
		return Facts.Height > 2.5f ? ETerragenLayer::Tall : Facts.Height > 0.6f ? ETerragenLayer::WaistHigh : ETerragenLayer::GroundCover;
	}

	FTerragenScatter MakeScatter(UStaticMesh& Mesh, ETerragenLayer Layer, const FMeshFacts& Facts)
	{
		FTerragenScatter S;
		S.Mesh = &Mesh;
		S.Layer = Layer;
		S.bCollision = Facts.bHasCollision;
		// Skip every level that is too heavy to scatter. In meshes made for Nanite, the first level can be lighter than the ones after it.
		if (const FStaticMeshRenderData* Render = Mesh.GetRenderData())
		{
			const auto Triangles = [Render](int32 L) { return Render->LODResources[L].GetNumTriangles(); };
			int32 Last = Render->LODResources.Num() - 1;
			// The last level is often a flat picture of the plant, which looks wrong up close
			if (Last > 0 && Triangles(Last) < 100 && Triangles(Last - 1) > Triangles(Last) * 8)
			{
				--Last;
			}
			for (int32 L = 0; L < FMath::Min(Last, 7); ++L)
			{
				if (Triangles(L) > TerragenBiomeFolders::TriangleLimit(Layer))
				{
					S.FirstDetailLevel = L + 1;
				}
			}
		}
		switch (Layer)
		{
		case ETerragenLayer::Tall:
			S.Spacing = FMath::Clamp(Facts.Width * 0.5f, 1.8f, 10.f);
			S.Slope = FFloatInterval(0, 34);
			S.ShoreDistance = FFloatInterval(2.5f, 100000);
			S.BlockRadius = FMath::Clamp(Facts.Trunk, 0.15f, 1.2f);
			S.Sink = 8;
			S.DrawDistance = FMath::Clamp(Facts.Height * 45, 120.f, 500.f);
			break;
		case ETerragenLayer::WaistHigh:
			S.Spacing = FMath::Clamp(Facts.Width * 0.6f, 0.5f, 4.f);
			S.Slope = FFloatInterval(0, 38);
			S.bBlocksWalking = false;
			S.bCollision = false;
			S.Upright = 0.7f;
			S.Sink = 4;
			S.DrawDistance = FMath::Clamp(Facts.Height * 60, 40.f, 120.f);
			break;
		case ETerragenLayer::Rock:
			S.Spacing = FMath::Clamp(Facts.Width * 1.1f, 0.6f, 12.f);
			S.Slope = FFloatInterval(0, 48);
			S.ShoreDistance = FFloatInterval(-0.5f, 100000);
			S.Scale = FFloatInterval(0.6f, 1.3f);
			S.Upright = 0.3f;
			S.BlockRadius = FMath::Clamp(Facts.Width * 0.42f, 0.2f, 6.f);
			S.bBlocksWalking = Facts.Height > 0.4f;
			S.Sink = Facts.Height * 100 * 0.15f;
			S.Clumping = 0.6f;
			S.DrawDistance = FMath::Clamp(FMath::Max(Facts.Height, Facts.Width) * 70, 50.f, 400.f);
			break;
		case ETerragenLayer::GroundCover:
			S.Spacing = 0;
			S.Slope = FFloatInterval(0, 36);
			S.ShoreDistance = FFloatInterval(0.5f, 100000);
			S.Scale = FFloatInterval(0.7f, 1.3f);
			S.bBlocksWalking = false;
			S.bCollision = false;
			S.bCastShadow = false;
			S.Upright = 0.4f;
			S.Sink = 1;
			S.DrawDistance = 35;
			break;
		}
		return S;
	}

	/** How thickly plants grow in a place with this name, 0 to 1 */
	float Lushness(const TArray<FString>& Words)
	{
		if (Mentions(Words, {TEXT("desert"), TEXT("dune"), TEXT("barren"), TEXT("waste"), TEXT("ice"), TEXT("snow"), TEXT("beach")})) { return 0.08f; }
		if (Mentions(Words, {TEXT("meadow"), TEXT("plain"), TEXT("field"), TEXT("grass"), TEXT("savanna"), TEXT("steppe"), TEXT("tundra"), TEXT("prairie"), TEXT("heath"), TEXT("moor")})) { return 0.15f; }
		if (Mentions(Words, {TEXT("jungle"), TEXT("rainforest")})) { return 1; }
		if (Mentions(Words, {TEXT("forest"), TEXT("wood"), TEXT("grove"), TEXT("taiga")})) { return 0.85f; }
		return 0.6f;
	}

	void GuessClimate(UTerragenBiome& Biome, const TArray<FString>& Words)
	{
		const auto Has = [&Words](std::initializer_list<const TCHAR*> K) { return Mentions(Words, K); };
		if (Has({TEXT("pine"), TEXT("fir"), TEXT("spruce"), TEXT("conifer"), TEXT("taiga"), TEXT("highland"), TEXT("mountain"), TEXT("alpine"), TEXT("tundra"), TEXT("snow"), TEXT("ice"), TEXT("north"), TEXT("frost"), TEXT("cold")}))
		{
			Biome.Temperature = FFloatInterval(0, 0.45f);
			Biome.WalkingEffort = 1.15f;
		}
		else if (Has({TEXT("desert"), TEXT("dune"), TEXT("savanna"), TEXT("canyon"), TEXT("badland")}))
		{
			Biome.Temperature = FFloatInterval(0.6f, 1);
			Biome.Moisture = FFloatInterval(0, 0.35f);
		}
		else if (Has({TEXT("jungle"), TEXT("rainforest"), TEXT("tropical"), TEXT("palm")}))
		{
			Biome.Temperature = FFloatInterval(0.65f, 1);
			Biome.Moisture = FFloatInterval(0.55f, 1);
			Biome.WalkingEffort = 1.3f;
		}
		else if (Has({TEXT("swamp"), TEXT("marsh"), TEXT("bog"), TEXT("wetland"), TEXT("fen"), TEXT("mangrove")}))
		{
			Biome.Moisture = FFloatInterval(0.7f, 1);
			Biome.WalkingEffort = 1.5f;
		}
		else if (Has({TEXT("meadow"), TEXT("plain"), TEXT("field"), TEXT("grass"), TEXT("steppe"), TEXT("prairie")}))
		{
			Biome.Temperature = FFloatInterval(0.4f, 0.95f);
			Biome.Moisture = FFloatInterval(0.1f, 0.6f);
		}
		else if (Has({TEXT("forest"), TEXT("wood"), TEXT("deciduous"), TEXT("broadleaf"), TEXT("birch"), TEXT("oak"), TEXT("beech"), TEXT("grove")}))
		{
			Biome.Temperature = FFloatInterval(0.35f, 1);
			Biome.Moisture = FFloatInterval(0.35f, 1);
			Biome.WalkingEffort = 1.1f;
		}
	}

	// ------------------------------------------------------------ Textures

	enum class ERole : uint8 { None, BaseColor, Normal, NormalGL, Packed, Roughness, Occlusion, Height, Unused };

	struct FSuffix
	{
		const TCHAR* Text;
		ERole Role;
		ETerragenPacking Packing = ETerragenPacking::OcclusionRoughnessHeight;
	};

	/** Splits "T_Forest_Floor_2K_N" into "T_Forest_Floor_2K" and Normal. */
	ERole RoleOf(FString Name, FString& Stem, ETerragenPacking& Packing)
	{
		// Some libraries put the resolution last
		for (const TCHAR* Size : {TEXT("_1k"), TEXT("_2k"), TEXT("_4k"), TEXT("_8k"), TEXT("_16k"), TEXT("_512"), TEXT("_1024"), TEXT("_2048"), TEXT("_4096")})
		{
			Name.RemoveFromEnd(Size, ESearchCase::IgnoreCase);
		}
		static const FSuffix Suffixes[] =
		{
			{TEXT("OcclusionRoughnessMetallic"), ERole::Packed, ETerragenPacking::OcclusionRoughnessMetallic},
			{TEXT("AmbientOcclusion"), ERole::Occlusion}, {TEXT("Ambient_Occlusion"), ERole::Occlusion},
			{TEXT("Displacement"), ERole::Height}, {TEXT("BaseColor"), ERole::BaseColor}, {TEXT("Base_Color"), ERole::BaseColor},
			{TEXT("Occlusion"), ERole::Occlusion}, {TEXT("Roughness"), ERole::Roughness}, {TEXT("NormalGL"), ERole::NormalGL},
			{TEXT("NormalDX"), ERole::Normal}, {TEXT("nor_gl"), ERole::NormalGL}, {TEXT("nor_dx"), ERole::Normal},
			{TEXT("Diffuse"), ERole::BaseColor}, {TEXT("Albedo"), ERole::BaseColor}, {TEXT("Normal"), ERole::Normal}, {TEXT("Height"), ERole::Height},
			{TEXT("Color"), ERole::BaseColor}, {TEXT("Rough"), ERole::Roughness}, {TEXT("ORDp"), ERole::Packed},
			{TEXT("Diff"), ERole::BaseColor}, {TEXT("Disp"), ERole::Height}, {TEXT("Bump"), ERole::Height},
			{TEXT("ORD"), ERole::Packed}, {TEXT("ORH"), ERole::Packed}, {TEXT("ARD"), ERole::Packed}, {TEXT("ARH"), ERole::Packed},
			{TEXT("ORM"), ERole::Packed, ETerragenPacking::OcclusionRoughnessMetallic}, {TEXT("ARM"), ERole::Packed, ETerragenPacking::OcclusionRoughnessMetallic},
			{TEXT("RAO"), ERole::Packed, ETerragenPacking::RoughnessOcclusionHeight}, {TEXT("ROH"), ERole::Packed, ETerragenPacking::RoughnessOcclusionHeight},
			{TEXT("MRO"), ERole::Packed, ETerragenPacking::MetallicRoughnessOcclusion}, {TEXT("MRA"), ERole::Packed, ETerragenPacking::MetallicRoughnessOcclusion},
			{TEXT("Nrm"), ERole::Normal}, {TEXT("Nor"), ERole::Normal}, {TEXT("Col"), ERole::BaseColor}, {TEXT("AO"), ERole::Occlusion}, {TEXT("BC"), ERole::BaseColor},
			{TEXT("D"), ERole::BaseColor}, {TEXT("B"), ERole::BaseColor}, {TEXT("A"), ERole::BaseColor}, {TEXT("C"), ERole::BaseColor},
			{TEXT("N"), ERole::Normal}, {TEXT("R"), ERole::Roughness}, {TEXT("H"), ERole::Height},
			// Maps the ground has no use for, listed so they are not taken for colours
			{TEXT("Metalness"), ERole::Unused}, {TEXT("Metallic"), ERole::Unused}, {TEXT("Specular"), ERole::Unused}, {TEXT("Emissive"), ERole::Unused},
			{TEXT("Opacity"), ERole::Unused}, {TEXT("Translucency"), ERole::Unused}, {TEXT("Thickness"), ERole::Unused}, {TEXT("Curvature"), ERole::Unused},
			{TEXT("Cavity"), ERole::Unused}, {TEXT("Mask"), ERole::Unused}, {TEXT("Gloss"), ERole::Unused}, {TEXT("Fuzz"), ERole::Unused},
			{TEXT("DpRF"), ERole::Unused}, {TEXT("ART"), ERole::Unused}, {TEXT("SSS"), ERole::Unused}, {TEXT("E"), ERole::Unused}, {TEXT("M"), ERole::Unused}, {TEXT("S"), ERole::Unused},
		};
		for (const FSuffix& S : Suffixes)
		{
			const FString Text(S.Text);
			if (!Name.EndsWith(Text, ESearchCase::IgnoreCase))
			{
				continue;
			}
			const FString Rest = Name.LeftChop(Text.Len());
			// Short endings only count after a separator, or every name ending in "d" would be a colour
			const bool bSeparated = Rest.EndsWith(TEXT("_")) || Rest.EndsWith(TEXT("-")) || Rest.EndsWith(TEXT(" "));
			if (bSeparated || (Text.Len() >= 5 && !Rest.IsEmpty()))
			{
				Stem = bSeparated ? Rest.LeftChop(1) : Rest;
				Packing = S.Packing;
				return S.Role;
			}
		}
		Stem = Name;
		return ERole::None;
	}

	struct FFoundSurface
	{
		FString Name;
		FString Sorted;
		FTerragenSurface Surface;
		/** Nothing in the name says it is a colour. */
		bool bGuess = false;
	};

	/** Everything a saved asset uses, directly or through something else */
	void AddUsed(FName Package, TSet<FName>& Used)
	{
		const IAssetRegistry& Registry = IAssetRegistry::GetChecked();
		TArray<FName> Pending = {Package};
		while (Pending.Num() > 0)
		{
			TArray<FName> Needs;
			Registry.GetDependencies(Pending.Pop(EAllowShrinking::No), Needs);
			for (const FName Need : Needs)
			{
				bool bSeen;
				Used.Add(Need, &bSeen);
				if (!bSeen && !Need.ToString().StartsWith(TEXT("/Engine")) && !Need.ToString().StartsWith(TEXT("/Script")))
				{
					Pending.Add(Need);
				}
			}
		}
	}

	/** What a mesh uses. The registry only knows about saved files, so meshes that are not saved yet are asked directly. */
	void AddUsed(const UStaticMesh& Mesh, TSet<FName>& Used)
	{
		AddUsed(Mesh.GetPackage()->GetFName(), Used);
		for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
		{
			TArray<UTexture*> Textures;
			if (Slot.MaterialInterface)
			{
				Slot.MaterialInterface->GetUsedTextures(Textures);
			}
			for (const UTexture* Texture : Textures)
			{
				Used.Add(Texture->GetPackage()->GetFName());
			}
			for (const UMaterialInterface* M = Slot.MaterialInterface; M; M = M->IsA<UMaterialInstance>() ? CastChecked<UMaterialInstance>(M)->Parent.Get() : nullptr)
			{
				Used.Add(M->GetPackage()->GetFName());
			}
		}
	}

	FString KindOfSurface(const FFoundSurface& Found)
	{
		if (Found.Sorted == TEXT("ground") || Found.Sorted == TEXT("cliff") || Found.Sorted == TEXT("shore"))
		{
			return Found.Sorted;
		}
		const TArray<FString> Words = WordsOf(Found.Name);
		// Ground words win, so that "forest floor with rocks" is still ground
		if (Mentions(Words, {TEXT("grass"), TEXT("forest"), TEXT("soil"), TEXT("moss"), TEXT("leaf"), TEXT("leave"), TEXT("dirt"), TEXT("meadow"), TEXT("needle"), TEXT("floor"), TEXT("mulch"), TEXT("snow"), TEXT("ground")})
			&& !Mentions(Words, {TEXT("gravel"), TEXT("cliff")}))
		{
			return TEXT("ground");
		}
		if (Mentions(Words, {TEXT("sand"), TEXT("shore"), TEXT("beach"), TEXT("gravel"), TEXT("pebble"), TEXT("river"), TEXT("mud"), TEXT("wet"), TEXT("silt"), TEXT("shingle")}))
		{
			return TEXT("shore");
		}
		if (Mentions(Words, {TEXT("cliff"), TEXT("rock"), TEXT("stone"), TEXT("granite"), TEXT("mountain"), TEXT("basalt"), TEXT("slate"), TEXT("limestone"), TEXT("sandstone")}))
		{
			return TEXT("cliff");
		}
		return TEXT("ground");
	}

	template <typename T>
	bool IsGone(const TSoftObjectPtr<T>& Ptr)
	{
		return !Ptr.IsNull() && !TerragenBiomeFolders::IsThere(Ptr.GetLongPackageName());
	}
}

int32 TerragenBiomeFolders::TriangleLimit(ETerragenLayer Layer)
{
	switch (Layer)
	{
	case ETerragenLayer::Tall: return 12000;
	case ETerragenLayer::GroundCover: return 700;
	default: return 5000;
	}
}

TArray<const UTexture*> TerragenBiomeFolders::TexturesOf(const UStaticMesh& Mesh)
{
	TSet<FName> Used;
	AddUsed(Mesh, Used);
	TArray<const UTexture*> Out;
	for (const FName Package : Used)
	{
		// Whatever a mesh needs is loaded with it
		const UPackage* Loaded = Package.ToString().StartsWith(TEXT("/Engine/")) ? nullptr : FindPackage(nullptr, *Package.ToString());
		if (const UTexture* Texture = Loaded ? Cast<UTexture>(Loaded->FindAssetInPackage()) : nullptr)
		{
			Out.Add(Texture);
		}
	}
	return Out;
}

TArray<FString> TerragenBiomeFolders::Find()
{
	const FString Root = GetDefault<UTerragenEditorSettings>()->BiomeFolder.Path;
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	TArray<FString> Out;
	Registry.GetSubPaths(Root, Out, false);
	// Folders made outside the editor may not be known yet
	FString Disk;
	if (FPackageName::TryConvertLongPackageNameToFilename(Root, Disk))
	{
		IFileManager::Get().IterateDirectory(*Disk, [&](const TCHAR* Path, bool bFolder)
		{
			if (bFolder)
			{
				Out.AddUnique(Root / FPaths::GetCleanFilename(Path));
			}
			return true;
		});
	}
	Out.Sort();
	return Out;
}

UTerragenBiome* TerragenBiomeFolders::Get(const FString& Folder)
{
	const FString Name = FPaths::GetCleanFilename(Folder);
	const FString Package = Folder / Name;
	if (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package))
	{
		if (UTerragenBiome* Biome = LoadObject<UTerragenBiome>(nullptr, *(Package + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			return Biome;
		}
	}
	// After a folder is renamed, the biome in it still has the old name
	TArray<FAssetData> Found;
	IAssetRegistry::GetChecked().GetAssetsByPath(*Folder, Found, false);
	const FAssetData* Renamed = Found.FindByPredicate([](const FAssetData& Data) { return Data.AssetClassPath == UTerragenBiome::StaticClass()->GetClassPathName(); });
	return Renamed ? Cast<UTerragenBiome>(Renamed->GetAsset()) : nullptr;
}

bool TerragenBiomeFolders::IsThere(const FString& Package)
{
	const UPackage* Loaded = FindPackage(nullptr, *Package);
	FPackagePath Path;
	return (Loaded && Loaded->FindAssetInPackage()) || (FPackagePath::TryFromPackageName(Package, Path) && FPackageName::DoesPackageExist(Path));
}

bool TerragenBiomeFolders::Loads(const FString& Package)
{
	const UPackage* Loaded = FindPackage(nullptr, *Package);
	if ((!Loaded || !Loaded->FindAssetInPackage()) && IsThere(Package))
	{
		Loaded = LoadPackage(nullptr, *Package, LOAD_NoWarn | LOAD_Quiet);
	}
	// A file that cannot be read gives an empty package rather than none
	return Loaded && Loaded->FindAssetInPackage();
}

bool TerragenBiomeFolders::Save(UObject* Asset)
{
	UPackage* Package = Asset->GetPackage();
	Package->MarkPackageDirty();
	return UEditorLoadingAndSavingUtils::SavePackages({Package}, false);
}

UTerragenBiome* TerragenBiomeFolders::BestBuiltIn(const FString& Name)
{
	const TArray<TSoftObjectPtr<UTerragenBiome>>& BuiltIn = GetDefault<UTerragenEditorSettings>()->BuiltInBiomes;
	const TArray<FString> Words = WordsOf(Name);
	int32 Best = 1;
	if (Mentions(Words, {TEXT("pine"), TEXT("fir"), TEXT("spruce"), TEXT("conifer"), TEXT("taiga"), TEXT("highland"), TEXT("mountain"), TEXT("alpine"), TEXT("tundra"), TEXT("snow")}))
	{
		Best = 2;
	}
	else if (Mentions(Words, {TEXT("meadow"), TEXT("plain"), TEXT("field"), TEXT("grass"), TEXT("steppe"), TEXT("prairie"), TEXT("savanna"), TEXT("desert"), TEXT("dune"), TEXT("beach")}))
	{
		Best = 0;
	}
	return BuiltIn.Num() > 0 ? BuiltIn[FMath::Min(Best, BuiltIn.Num() - 1)].LoadSynchronous() : nullptr;
}

UTerragenBiome* TerragenBiomeFolders::Create(const FString& InName, FText& Problem)
{
	const FString Name = InName.TrimStartAndEnd().Replace(TEXT(" "), TEXT("_"));
	const FString Folder = GetDefault<UTerragenEditorSettings>()->BiomeFolder.Path / Name;
	FText Reason;
	if (Name.IsEmpty() || !FName(*Name).IsValidObjectName(Reason) || !FPackageName::IsValidLongPackageName(Folder / Name, false, &Reason))
	{
		Problem = Name.IsEmpty() ? LOCTEXT("NoName", "Type a name first.") : Reason;
		return nullptr;
	}
	if (Get(Folder))
	{
		Problem = FText::Format(LOCTEXT("Taken", "There is already a biome called {0}."), FText::FromString(Name));
		return nullptr;
	}
	for (const TCHAR* Sub : {TEXT("Ground"), TEXT("Cliff"), TEXT("Shore"), TEXT("Trees"), TEXT("Bushes"), TEXT("GroundCover"), TEXT("Rocks")})
	{
		IFileManager::Get().MakeDirectory(*FPackageName::LongPackageNameToFilename(Folder / Sub), true);
		IAssetRegistry::GetChecked().AddPath(Folder / Sub);
	}
	TArray<FString> Notes;
	UTerragenBiome* Biome = Scan(Folder, Notes);
	Problem = Biome ? FText() : FText::FromString(FString::Join(Notes, TEXT("\n")));
	return Biome;
}

UTerragenBiome* TerragenBiomeFolders::Scan(const FString& Folder, TArray<FString>& Notes)
{
	const FString Name = FPaths::GetCleanFilename(Folder);
	const TArray<FString> NameWords = WordsOf(Name);
	UTerragenBiome* Biome = Get(Folder);
	const bool bNew = !Biome;
	if (bNew)
	{
		// Something else in the folder may have its name, such as the mesh Oak in the folder Oak
		FString Free = Name;
		while (IsThere(Folder / Free))
		{
			if (!Loads(Folder / Free))
			{
				Notes.Add(FString::Printf(TEXT("%s: %s cannot be read. It may be damaged or saved by a newer Unreal, so the folder was left alone."), *Name, *Free));
				return nullptr;
			}
			Free += TEXT("_Biome");
		}
		Biome = NewObject<UTerragenBiome>(CreatePackage(*(Folder / Free)), *Free, RF_Public | RF_Standalone | RF_Transactional);
		Biome->DisplayName = FText::FromString(FName::NameToDisplayString(Name, false));
		GuessClimate(*Biome, NameWords);
		FAssetRegistryModule::AssetCreated(Biome);
	}
	bool bChanged = bNew;
	if (Biome->GetName() != Name && Biome->DisplayName.ToString() == FName::NameToDisplayString(Biome->GetName(), false))
	{
		Biome->DisplayName = FText::FromString(FName::NameToDisplayString(Name, false));
		bChanged |= Biome->DisplayName.ToString() != FName::NameToDisplayString(Biome->GetName(), false);
	}
	const FString Label = Biome->DisplayName.ToString();

	// ---- Everything in the folder and in the folders linked to it
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	TArray<TPair<FAssetData, FString>> Assets;
	TArray<FString> Folders = {Folder};
	for (const FDirectoryPath& Linked : Biome->LinkedFolders)
	{
		if (!Linked.Path.IsEmpty())
		{
			Folders.Add(Linked.Path);
		}
	}
	Registry.ScanPathsSynchronous(Folders, true);
	for (const FString& F : Folders)
	{
		TArray<FAssetData> Found;
		Registry.GetAssetsByPath(*F, Found, true);
		for (const FAssetData& Data : Found)
		{
			Assets.Add({Data, SortedInto(F, Data.PackagePath.ToString())});
		}
	}
	Assets.Sort([](const auto& A, const auto& B) { return A.Key.PackageName.Compare(B.Key.PackageName) < 0; });

	// ---- Files that Unreal cannot read do not count as assets. Say so, because nothing else will
	TSet<FName> Known;
	TArray<FString> Unreadable;
	for (const TPair<FAssetData, FString>& Asset : Assets)
	{
		Known.Add(Asset.Key.PackageName);
	}
	const auto Look = [&](const FString& Package)
	{
		bool bSeen;
		Known.Add(FName(Package), &bSeen);
		if (!bSeen && IsThere(Package) && !Loads(Package))
		{
			Unreadable.Add(FPackageName::GetShortName(Package));
		}
	};
	for (const FString& F : Folders)
	{
		FString Disk;
		if (FPackageName::TryConvertLongPackageNameToFilename(F, Disk))
		{
			IFileManager::Get().IterateDirectoryRecursively(*Disk, [&](const TCHAR* File, bool bFolder)
			{
				FString Package;
				if (!bFolder && FPaths::GetExtension(File) == TEXT("uasset") && FPackageName::TryConvertFilenameToLongPackageName(File, Package))
				{
					Look(Package);
				}
				return true;
			});
		}
	}
	for (const FTerragenScatter& S : Biome->Scatter)
	{
		if (!S.Mesh.IsNull())
		{
			Look(S.Mesh.GetLongPackageName());
		}
	}

	// ---- Meshes
	const int32 Before = Biome->Scatter.Num();
	TArray<FString> Gone;
	Biome->Scatter.RemoveAll([&Gone](const FTerragenScatter& S)
	{
		if (IsGone(S.Mesh))
		{
			Gone.Add(S.Mesh.GetAssetName());
			return true;
		}
		return false;
	});
	bChanged |= Biome->Scatter.Num() != Before;
	if (Gone.Num() > 0)
	{
		Notes.Add(FString::Printf(TEXT("%s: dropped deleted meshes %s"), *Label, *FString::Join(Gone, TEXT(", "))));
	}
	TSet<FName> UsedByMeshes;
	TArray<FString> NotStatic;
	TMap<ETerragenLayer, TArray<FString>> Added;
	TMap<ETerragenLayer, TPair<float, int32>> Thickness;
	int64 CoverTriangles = 0;
	for (const TPair<FAssetData, FString>& Asset : Assets)
	{
		// Remember which materials and textures belong to meshes, so they are not mistaken for ground
		if (Asset.Key.AssetClassPath.GetAssetName() == TEXT("SkeletalMesh"))
		{
			NotStatic.Add(Asset.Key.AssetName.ToString());
			AddUsed(Asset.Key.PackageName, UsedByMeshes);
		}
		if (Asset.Key.AssetClassPath != UStaticMesh::StaticClass()->GetClassPathName())
		{
			continue;
		}
		AddUsed(Asset.Key.PackageName, UsedByMeshes);
		if (Asset.Key.IsAssetLoaded() && Asset.Key.GetPackage() && Asset.Key.GetPackage()->IsDirty())
		{
			AddUsed(*CastChecked<UStaticMesh>(Asset.Key.GetAsset()), UsedByMeshes);
		}
		const FString MeshName = Asset.Key.AssetName.ToString();
		if (IsStandIn(MeshName))
		{
			continue;
		}
		if (Biome->Scatter.ContainsByPredicate([&](const FTerragenScatter& S) { return S.Mesh.ToSoftObjectPath() == Asset.Key.GetSoftObjectPath(); }))
		{
			continue;
		}
		UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.Key.GetAsset());
		if (!Mesh)
		{
			Unreadable.AddUnique(MeshName);
			continue;
		}
		const FMeshFacts Facts = Measure(*Mesh);
		const ETerragenLayer Layer = Classify(MeshName, Asset.Value, Facts);
		const FTerragenScatter& S = Biome->Scatter.Add_GetRef(MakeScatter(*Mesh, Layer, Facts));
		Added.FindOrAdd(Layer).Add(MeshName);
		TPair<float, int32>& T = Thickness.FindOrAdd(Layer, {0.f, 0});
		T.Key += FMath::Max(Layer == ETerragenLayer::GroundCover ? Facts.Width : S.Spacing, 0.1f);
		++T.Value;
		CoverTriangles += Layer == ETerragenLayer::GroundCover ? Mesh->GetNumTriangles(S.FirstDetailLevel) : 0;
		bChanged = true;
		if (Layer == ETerragenLayer::Tall && !Facts.bHasCollision)
		{
			Notes.Add(FString::Printf(TEXT("%s: %s has no collision, so players can walk through its trunk."), *Label, *MeshName));
		}
	}

	if (Unreadable.Num() > 0)
	{
		Notes.Add(FString::Printf(TEXT("%s: could not read %s. Such files are damaged or were saved by a newer Unreal. They are left out for now."), *Label, *FString::Join(Unreadable, TEXT(", "))));
	}
	if (NotStatic.Num() > 0)
	{
		Notes.Add(FString::Printf(TEXT("%s: left out %s. Terragen scatters static meshes, not skeletal ones."), *Label, *FString::Join(NotStatic, TEXT(", "))));
	}

	// Guess how thickly each kind grows, the first time there is something to grow
	const UTerragenBiome* Defaults = GetDefault<UTerragenBiome>();
	const float Lush = Lushness(NameWords);
	const auto Guess = [&](ETerragenLayer Layer, float UTerragenBiome::* Density, TFunctionRef<float(float)> From)
	{
		const TPair<float, int32>* T = Thickness.Find(Layer);
		if (T && Biome->*Density == Defaults->*Density)
		{
			Biome->*Density = FMath::RoundToFloat(From(T->Key / T->Value) * 100) / 100;
		}
	};
	Guess(ETerragenLayer::Tall, &UTerragenBiome::Trees, [Lush](float Gap) { return FMath::Clamp(Lush * 100 / (Gap * Gap * 2.6f), 0.05f, 8.f); });
	Guess(ETerragenLayer::WaistHigh, &UTerragenBiome::Bushes, [Lush](float Gap) { return FMath::Clamp((0.3f + 0.7f * Lush) * 100 / (Gap * Gap * 14), 0.2f, 10.f); });
	Guess(ETerragenLayer::Rock, &UTerragenBiome::Rocks, [](float Gap) { return FMath::Clamp(100 / (Gap * Gap * 60), 0.05f, 1.5f); });
	Guess(ETerragenLayer::GroundCover, &UTerragenBiome::GroundCover, [&](float Width)
	{
		// Heavy plants grow thinner, so that everything in view stays under about three million triangles
		const float Affordable = 80000.f / FMath::Max(float(CoverTriangles) / Thickness[ETerragenLayer::GroundCover].Value, 1.f);
		return FMath::Clamp(FMath::Min(100 / (Width * Width * 1.6f), Affordable), 40.f, 700.f);
	});

	// ---- Ground textures
	TMap<FString, FFoundSurface> Surfaces;
	for (const TPair<FAssetData, FString>& Asset : Assets)
	{
		const bool bSortedAsGround = Asset.Value == TEXT("ground") || Asset.Value == TEXT("cliff") || Asset.Value == TEXT("shore");
		if (Asset.Key.AssetClassPath != UTexture2D::StaticClass()->GetClassPathName() || (UsedByMeshes.Contains(Asset.Key.PackageName) && !bSortedAsGround))
		{
			continue;
		}
		FString Stem;
		ETerragenPacking Packing;
		const ERole Role = RoleOf(Asset.Key.AssetName.ToString(), Stem, Packing);
		if (Role == ERole::Unused || (!bSortedAsGround && IsStandIn(Stem)))
		{
			continue;
		}
		// Some packs name one set both "Forest_Floor" and "ForestFloor"
		FFoundSurface& Found = Surfaces.FindOrAdd(Asset.Key.PackagePath.ToString() / Stem.ToLower().Replace(TEXT("_"), TEXT("")).Replace(TEXT("-"), TEXT("")).Replace(TEXT(" "), TEXT("")));
		Found.Name = Role == ERole::BaseColor || Found.Name.IsEmpty() ? Stem : Found.Name;
		Found.Sorted = Asset.Value;
		const TSoftObjectPtr<UTexture2D> Texture(Asset.Key.GetSoftObjectPath());
		switch (Role)
		{
		case ERole::None: Found.bGuess = Found.Surface.BaseColor.IsNull(); Found.Surface.BaseColor = Found.bGuess ? Texture : Found.Surface.BaseColor; break;
		case ERole::BaseColor: Found.Surface.BaseColor = Texture; break;
		case ERole::NormalGL: Found.Surface.Normal = Found.Surface.Normal.IsNull() ? Texture : Found.Surface.Normal; Found.Surface.bFlipNormalGreen = Found.Surface.Normal == Texture; break;
		case ERole::Normal: Found.Surface.Normal = Texture; Found.Surface.bFlipNormalGreen = false; break;
		case ERole::Packed: Found.Surface.Packed = Texture; Found.Surface.PackedChannels = Packing; break;
		case ERole::Roughness: Found.Surface.Roughness = Texture; break;
		case ERole::Occlusion: Found.Surface.Occlusion = Texture; break;
		case ERole::Height: Found.Surface.Height = Texture; break;
		default: break;
		}
	}
	TArray<FFoundSurface> Usable;
	TSet<FName> SurfaceTextures;
	for (const auto& Pair : Surfaces)
	{
		// "Floor_D" and "Floor_N" beside "Floor_Extra" means the last is some other part of the same surface
		const bool bExtra = Pair.Value.bGuess && Algo::AnyOf(Surfaces, [&Pair](const auto& Other)
		{
			return !Other.Value.bGuess && !Other.Value.Surface.BaseColor.IsNull() && FPaths::GetPath(Pair.Key) == FPaths::GetPath(Other.Key) && Pair.Value.Name.StartsWith(Other.Value.Name + TEXT("_"));
		});
		if (!Pair.Value.Surface.BaseColor.IsNull() && !bExtra)
		{
			Usable.Add(Pair.Value);
			SurfaceTextures.Add(*Pair.Value.Surface.BaseColor.GetLongPackageName());
		}
	}
	// Materials count when their textures are not in the folder
	for (const TPair<FAssetData, FString>& Asset : Assets)
	{
		const UClass* Class = Asset.Key.GetClass();
		const bool bSortedAsGround = Asset.Value == TEXT("ground") || Asset.Value == TEXT("cliff") || Asset.Value == TEXT("shore");
		if (Class && Class->IsChildOf<UMaterialInterface>() && !UsedByMeshes.Contains(Asset.Key.PackageName) && (bSortedAsGround || !IsStandIn(Asset.Key.AssetName.ToString())))
		{
			TSet<FName> Uses;
			AddUsed(Asset.Key.PackageName, Uses);
			if (Uses.Intersect(SurfaceTextures).Num() > 0)
			{
				continue;
			}
			// A parent material kept beside its instances is not a surface itself
			TArray<FName> Users;
			Registry.GetReferencers(Asset.Key.PackageName, Users);
			if (Class->GetFName() == TEXT("Material") && Users.ContainsByPredicate([&](FName User) { return User != Biome->GetPackage()->GetFName() && User != Asset.Key.PackageName; }))
			{
				continue;
			}
			FFoundSurface& Found = Usable.AddDefaulted_GetRef();
			Found.Name = Asset.Key.AssetName.ToString();
			Found.Sorted = Asset.Value;
			Found.Surface.Material = TSoftObjectPtr<UMaterialInterface>(Asset.Key.GetSoftObjectPath());
		}
	}
	const auto Fill = [&](FTerragenSurface UTerragenBiome::* Part, const TCHAR* Kind)
	{
		FTerragenSurface& Slot = Biome->*Part;
		if (IsGone(Slot.BaseColor) || IsGone(Slot.Material))
		{
			Notes.Add(FString::Printf(TEXT("%s: the %s texture was deleted, so another takes its place"), *Label, Kind));
			Slot = FTerragenSurface();
			bChanged = true;
		}
		TArray<FString> Spare;
		for (const FFoundSurface& Found : Usable)
		{
			if (KindOfSurface(Found) != Kind)
			{
				continue;
			}
			if (!Slot.HasSource())
			{
				Slot = Found.Surface;
				bChanged = true;
				Notes.Add(FString::Printf(TEXT("%s: %s uses %s"), *Label, Kind, *Found.Name));
			}
			else if (Slot.BaseColor != Found.Surface.BaseColor || Slot.Material != Found.Surface.Material)
			{
				Spare.Add(Found.Name);
			}
		}
		if (Spare.Num() > 0)
		{
			Notes.Add(FString::Printf(TEXT("%s: also found %s for the %s. Open the biome to choose a different one."), *Label, *FString::Join(Spare, TEXT(", ")), Kind));
		}
	};
	Fill(&UTerragenBiome::Ground, TEXT("ground"));
	Fill(&UTerragenBiome::Cliff, TEXT("cliff"));
	Fill(&UTerragenBiome::Shore, TEXT("shore"));

	const TPair<ETerragenLayer, const TCHAR*> LayerNames[] = {{ETerragenLayer::Tall, TEXT("trees")}, {ETerragenLayer::WaistHigh, TEXT("bushes")}, {ETerragenLayer::Rock, TEXT("rocks")}, {ETerragenLayer::GroundCover, TEXT("ground cover")}};
	for (const auto& Layer : LayerNames)
	{
		if (const TArray<FString>* Names = Added.Find(Layer.Key))
		{
			Notes.Add(FString::Printf(TEXT("%s: added %d %s (%s)"), *Label, Names->Num(), Layer.Value, *FString::Join(*Names, TEXT(", "))));
		}
	}
	if (bChanged)
	{
		Save(Biome);
	}
	return Biome;
}

#undef LOCTEXT_NAMESPACE

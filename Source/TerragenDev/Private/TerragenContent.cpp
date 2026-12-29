// Builds the plugin's built-in content from the files made by Tools/make_textures.py and Tools/make_meshes.py.
// Always run this with UE 5.7, because 5.8 can open its assets but not the other way round. See Tools/build_content.sh.

#include "TerragenDevTools.h"

#if WITH_EDITOR

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "ImageUtils.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionPerInstanceFadeAmount.h"
#include "Materials/MaterialExpressionPerInstanceRandom.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionPreSkinnedNormal.h"
#include "Materials/MaterialExpressionPreSkinnedPosition.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionSkyAtmosphereLightDirection.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionTransformPosition.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionVertexTangentWS.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/FileHelper.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/BufferReader.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "TerragenBiome.h"
#include "TerragenBiomeFolders.h"
#include "TerragenSurfaceBaker.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"

namespace
{
	bool GAllGood = true;

	template <typename T>
	T* MakeAsset(const FString& Folder, const FString& Name)
	{
		UPackage* Package = CreatePackage(*(TEXT("/Terragen") / Folder / Name));
		Package->FullyLoad();
		T* Asset = FindObject<T>(Package, *Name);
		if (!Asset)
		{
			Asset = NewObject<T>(Package, *Name, RF_Public | RF_Standalone);
			FAssetRegistryModule::AssetCreated(Asset);
		}
		return Asset;
	}

	void Keep(UObject* Asset)
	{
		const bool bSaved = TerragenBiomeFolders::Save(Asset);
		GAllGood &= bSaved;
		UE_LOG(LogTerragen, Display, TEXT("%s %s"), bSaved ? TEXT("Saved") : TEXT("COULD NOT SAVE"), *Asset->GetPathName());
	}

	// ------------------------------------------------------------ Textures

	UTexture2D* ImportTexture(const FString& File, bool bColor)
	{
		UTexture2D* Texture = MakeAsset<UTexture2D>(TEXT("Textures"), TEXT("T_") + FPaths::GetBaseFilename(File));
		TArray64<uint8> Bytes;
		FImage Image;
		if (!FFileHelper::LoadFileToArray(Bytes, *File) || !FImageUtils::DecompressImage(Bytes.GetData(), Bytes.Num(), Image))
		{
			UE_LOG(LogTerragen, Error, TEXT("Could not read %s"), *File);
			GAllGood = false;
			return Texture;
		}
		Texture->PreEditChange(nullptr);
		if (File.EndsWith(TEXT(".jpg")))
		{
			// Keep the small original instead of storing the unpacked pixels
			Texture->Source.InitWithCompressedSourceData(Image.SizeX, Image.SizeY, 1, TSF_BGRA8, Bytes, TSCF_JPEG);
		}
		else
		{
			Texture->Source.Init(Image);
			Texture->Source.Compress();
		}
		Texture->SRGB = bColor;
		Texture->CompressionSettings = File.Contains(TEXT("_Normal")) ? TC_Normalmap : bColor ? TC_Default : TC_BC7;
		Texture->LODGroup = File.Contains(TEXT("_Normal")) ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
		Texture->PostEditChange();
		FTextureCompilingManager::Get().FinishCompilation({Texture});
		Keep(Texture);
		return Texture;
	}

	// ------------------------------------------------------------ Materials

	/** A little shorthand for building material graphs */
	struct FGraph
	{
		UMaterial* Material;
		int32 Count = 0;

		explicit FGraph(const TCHAR* Name) : Material(MakeAsset<UMaterial>(TEXT("Materials"), Name))
		{
			// Start from nothing when rebuilding: the engine's own function leaves some kinds of node behind
			Material->GetExpressionCollection().Empty();
		}
		template <typename T>
		T* Add()
		{
			++Count;
			return CastChecked<T>(UMaterialEditingLibrary::CreateMaterialExpression(Material, T::StaticClass(), -400 - Count % 4 * 300, Count / 4 * 220));
		}
		void Link(UMaterialExpression* From, const TCHAR* Output, UMaterialExpression* To, const TCHAR* Input)
		{
			if (!UMaterialEditingLibrary::ConnectMaterialExpressions(From, Output, To, Input))
			{
				UE_LOG(LogTerragen, Error, TEXT("%s: could not connect %s.%s to %s.%s"), *Material->GetName(), *From->GetName(), Output, *To->GetName(), Input);
				GAllGood = false;
			}
		}
		void Out(UMaterialExpression* From, const TCHAR* Output, EMaterialProperty Property)
		{
			if (!UMaterialEditingLibrary::ConnectMaterialProperty(From, Output, Property))
			{
				UE_LOG(LogTerragen, Error, TEXT("%s: could not connect %s.%s to the material"), *Material->GetName(), *From->GetName(), Output);
				GAllGood = false;
			}
		}
		UMaterialExpression* Number(float Value)
		{
			UMaterialExpressionConstant* E = Add<UMaterialExpressionConstant>();
			E->R = Value;
			return E;
		}
		UMaterialExpression* Join(UMaterialExpression* A, const TCHAR* OutA, UMaterialExpression* B, const TCHAR* OutB)
		{
			UMaterialExpressionAppendVector* E = Add<UMaterialExpressionAppendVector>();
			Link(A, OutA, E, TEXT("A"));
			Link(B, OutB, E, TEXT("B"));
			return E;
		}
		/** Works a value out once per vertex and blends it across the triangle. */
		UMaterialExpression* PerVertex(UMaterialExpression* From)
		{
			UMaterialExpressionVertexInterpolator* E = Add<UMaterialExpressionVertexInterpolator>();
			Link(From, TEXT(""), E, TEXT(""));
			return E;
		}
		UMaterialExpression* Coordinates(int32 Index)
		{
			UMaterialExpressionTextureCoordinate* E = Add<UMaterialExpressionTextureCoordinate>();
			E->CoordinateIndex = Index;
			return E;
		}
		/** Reads numbers the tile component hands over. */
		UMaterialExpression* TileVector(const TCHAR* Name, uint8 Index)
		{
			UMaterialExpressionVectorParameter* E = Add<UMaterialExpressionVectorParameter>();
			E->ParameterName = Name;
			E->bUseCustomPrimitiveData = true;
			E->PrimitiveDataIndex = Index;
			return E;
		}
		UMaterialExpression* TileNumber(const TCHAR* Name, uint8 Index, float Default)
		{
			UMaterialExpressionScalarParameter* E = Add<UMaterialExpressionScalarParameter>();
			E->ParameterName = Name;
			E->DefaultValue = Default;
			E->bUseCustomPrimitiveData = true;
			E->PrimitiveDataIndex = Index;
			return E;
		}
		UMaterialExpression* Picture(UTexture* Texture)
		{
			UMaterialExpressionTextureObject* E = Add<UMaterialExpressionTextureObject>();
			E->Texture = Texture;
			E->SamplerType = SAMPLERTYPE_LinearColor;
			return E;
		}
		UMaterialExpression* Turn(UMaterialExpression* From, const TCHAR* Output, EMaterialVectorCoordTransformSource Source, EMaterialVectorCoordTransform Target)
		{
			UMaterialExpressionTransform* E = Add<UMaterialExpressionTransform>();
			E->TransformSourceType = Source;
			E->TransformType = Target;
			Link(From, Output, E, TEXT(""));
			return E;
		}
		UMaterialExpressionCustom* Code(const FString& Text, ECustomMaterialOutputType Type, std::initializer_list<const TCHAR*> Inputs, std::initializer_list<TPair<const TCHAR*, ECustomMaterialOutputType>> Outputs = {})
		{
			UMaterialExpressionCustom* E = Add<UMaterialExpressionCustom>();
			E->Code = Text;
			E->OutputType = Type;
			E->Inputs.Reset();
			for (const TCHAR* Input : Inputs)
			{
				E->Inputs.AddDefaulted_GetRef().InputName = Input;
			}
			for (const auto& Output : Outputs)
			{
				FCustomOutput& O = E->AdditionalOutputs.AddDefaulted_GetRef();
				O.OutputName = Output.Key;
				O.OutputType = Output.Value;
			}
			E->RebuildOutputs();
			return E;
		}
		void Finish()
		{
			UMaterialEditingLibrary::LayoutMaterialExpressions(Material);
			UMaterialEditingLibrary::RecompileMaterial(Material);
			Keep(Material);
		}
	};

	FString Shader(const FString& Tools, const TCHAR* Name)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *(Tools / TEXT("Shaders") / Name)))
		{
			UE_LOG(LogTerragen, Error, TEXT("Could not read %s"), Name);
			GAllGood = false;
		}
		return Text;
	}

	UMaterialInterface* MakeGround(const FString& Tools, UTexture* Noise)
	{
		FTerragenSurfaceBaker Baker;
		Baker.Add(FTerragenSurface(), TEXT("Plain"));
		UTexture2DArray* Colors = MakeAsset<UTexture2DArray>(TEXT("Textures"), TEXT("T_PlainColors"));
		UTexture2DArray* Normals = MakeAsset<UTexture2DArray>(TEXT("Textures"), TEXT("T_PlainNormals"));
		TArray<FString> Notes;
		Baker.Bake(*Colors, *Normals, 256, Notes);
		FTextureCompilingManager::Get().FinishCompilation({Colors, Normals});
		Keep(Colors);
		Keep(Normals);

		FGraph G(TEXT("M_TerragenGround"));
		G.Material->bTangentSpaceNormal = false;
		UMaterialExpressionCustom* Code = G.Code(Shader(Tools, TEXT("TerragenGround.hlsl")), CMOT_Float3,
			{TEXT("Colors"), TEXT("Normals"), TEXT("Noise"), TEXT("Place"), TEXT("Up"), TEXT("WeightsA"), TEXT("WeightsB"), TEXT("Info"), TEXT("SlicesA"), TEXT("SlicesB"), TEXT("SizesA"), TEXT("SizesB"), TEXT("Radius"), TEXT("Away")},
			{{TEXT("OutNormal"), CMOT_Float3}, {TEXT("OutRoughness"), CMOT_Float1}, {TEXT("OutOcclusion"), CMOT_Float1}});
		const auto Array = [&G](const TCHAR* Name, UTexture* Texture, EMaterialSamplerType Type)
		{
			UMaterialExpressionTextureObjectParameter* E = G.Add<UMaterialExpressionTextureObjectParameter>();
			E->ParameterName = Name;
			E->Texture = Texture;
			E->SamplerType = Type;
			return E;
		};
		G.Link(Array(TEXT("SurfaceColors"), Colors, SAMPLERTYPE_Color), TEXT(""), Code, TEXT("Colors"));
		G.Link(Array(TEXT("SurfaceNormals"), Normals, SAMPLERTYPE_LinearColor), TEXT(""), Code, TEXT("Normals"));
		G.Link(G.Picture(Noise), TEXT(""), Code, TEXT("Noise"));
		G.Link(G.PerVertex(G.Add<UMaterialExpressionPreSkinnedPosition>()), TEXT(""), Code, TEXT("Place"));
		G.Link(G.PerVertex(G.Add<UMaterialExpressionPreSkinnedNormal>()), TEXT(""), Code, TEXT("Up"));
		UMaterialExpression* Vertex = G.Add<UMaterialExpressionVertexColor>();
		G.Link(G.Join(Vertex, TEXT(""), Vertex, TEXT("A")), TEXT(""), Code, TEXT("WeightsA"));
		G.Link(G.Join(G.Coordinates(1), TEXT(""), G.Coordinates(2), TEXT("")), TEXT(""), Code, TEXT("WeightsB"));
		G.Link(G.Coordinates(0), TEXT(""), Code, TEXT("Info"));
		G.Link(G.TileVector(TEXT("Slices A"), 0), TEXT("RGBA"), Code, TEXT("SlicesA"));
		G.Link(G.TileVector(TEXT("Slices B"), 4), TEXT("RGBA"), Code, TEXT("SlicesB"));
		G.Link(G.TileVector(TEXT("Sizes A"), 8), TEXT("RGBA"), Code, TEXT("SizesA"));
		G.Link(G.TileVector(TEXT("Sizes B"), 12), TEXT("RGBA"), Code, TEXT("SizesB"));
		G.Link(G.TileNumber(TEXT("Planet Radius"), 16, 25000), TEXT(""), Code, TEXT("Radius"));
		G.Link(G.Add<UMaterialExpressionPixelDepth>(), TEXT(""), Code, TEXT("Away"));
		G.Out(Code, TEXT("return"), MP_BaseColor);
		G.Out(G.Turn(Code, TEXT("OutNormal"), TRANSFORMSOURCE_Local, TRANSFORM_World), TEXT(""), MP_Normal);
		G.Out(Code, TEXT("OutRoughness"), MP_Roughness);
		G.Out(Code, TEXT("OutOcclusion"), MP_AmbientOcclusion);
		G.Out(G.Number(0.18f), TEXT(""), MP_Specular);
		G.Finish();
		return G.Material;
	}

	UMaterialInterface* MakeWater(const FString& Tools, UTexture* Waves)
	{
		FGraph G(TEXT("M_TerragenWater"));
		G.Material->bTangentSpaceNormal = false;
		G.Material->SetShadingModel(MSM_SingleLayerWater);
		UMaterialExpressionCustom* Code = G.Code(Shader(Tools, TEXT("TerragenWater.hlsl")), CMOT_Float3,
			{TEXT("Waves"), TEXT("Place"), TEXT("Up"), TEXT("Stream"), TEXT("Radius"), TEXT("Flowing"), TEXT("Depth"), TEXT("Clock"), TEXT("Away")}, {{TEXT("OutFoam"), CMOT_Float1}});
		G.Link(G.Picture(Waves), TEXT(""), Code, TEXT("Waves"));
		G.Link(G.PerVertex(G.Add<UMaterialExpressionPreSkinnedPosition>()), TEXT(""), Code, TEXT("Place"));
		G.Link(G.PerVertex(G.Add<UMaterialExpressionPreSkinnedNormal>()), TEXT(""), Code, TEXT("Up"));
		G.Link(G.Turn(G.Add<UMaterialExpressionVertexTangentWS>(), TEXT(""), TRANSFORMSOURCE_World, TRANSFORM_Local), TEXT(""), Code, TEXT("Stream"));
		G.Link(G.TileNumber(TEXT("Planet Radius"), 16, 25000), TEXT(""), Code, TEXT("Radius"));
		G.Link(G.Add<UMaterialExpressionVertexColor>(), TEXT("R"), Code, TEXT("Flowing"));
		UMaterialExpression* Depth = G.Code(TEXT("return UV.x;"), CMOT_Float1, {TEXT("UV")});
		G.Link(G.Coordinates(0), TEXT(""), Depth, TEXT("UV"));
		G.Link(Depth, TEXT(""), Code, TEXT("Depth"));
		G.Link(G.Add<UMaterialExpressionTime>(), TEXT(""), Code, TEXT("Clock"));
		G.Link(G.Add<UMaterialExpressionPixelDepth>(), TEXT(""), Code, TEXT("Away"));
		G.Out(G.Turn(Code, TEXT("return"), TRANSFORMSOURCE_Local, TRANSFORM_World), TEXT(""), MP_Normal);

		// Colours: how strongly each cm of water swallows and scatters light
		const auto Color = [&G](const TCHAR* Name, FLinearColor Value)
		{
			UMaterialExpressionVectorParameter* E = G.Add<UMaterialExpressionVectorParameter>();
			E->ParameterName = Name;
			E->DefaultValue = Value;
			return E;
		};
		UMaterialExpression* Body = G.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>();
		// Unreal lights water as if the planet were not in the way, so far water would glow all night
		UMaterialExpression* Scatter = G.Code(TEXT("return PerMetre / 100 * smoothstep(-0.25, -0.05, dot(normalize(Up), Sun));"), CMOT_Float3, {TEXT("PerMetre"), TEXT("Up"), TEXT("Sun")});
		G.Link(Color(TEXT("Scattering Per Metre"), FLinearColor(0.10f, 0.15f, 0.145f)), TEXT("RGB"), Scatter, TEXT("PerMetre"));
		G.Link(G.Turn(G.PerVertex(G.Add<UMaterialExpressionPreSkinnedNormal>()), TEXT(""), TRANSFORMSOURCE_Local, TRANSFORM_World), TEXT(""), Scatter, TEXT("Up"));
		G.Link(G.Add<UMaterialExpressionSkyAtmosphereLightDirection>(), TEXT(""), Scatter, TEXT("Sun"));
		G.Link(Scatter, TEXT(""), Body, TEXT("ScatteringCoefficients"));
		UMaterialExpression* Absorb = G.Code(TEXT("return PerMetre / 100;"), CMOT_Float3, {TEXT("PerMetre")});
		G.Link(Color(TEXT("Absorption Per Metre"), FLinearColor(0.62f, 0.27f, 0.25f)), TEXT("RGB"), Absorb, TEXT("PerMetre"));
		G.Link(Absorb, TEXT(""), Body, TEXT("AbsorptionCoefficients"));
		G.Link(G.Number(0.1f), TEXT(""), Body, TEXT("PhaseG"));
		G.Out(Color(TEXT("Foam Color"), FLinearColor(0.62f, 0.64f, 0.61f)), TEXT("RGB"), MP_BaseColor);
		G.Out(Code, TEXT("OutFoam"), MP_Opacity);
		UMaterialExpression* Rough = G.Code(TEXT("return lerp(0.16, 0.9, Foam);"), CMOT_Float1, {TEXT("Foam")});
		G.Link(Code, TEXT("OutFoam"), Rough, TEXT("Foam"));
		G.Out(Rough, TEXT(""), MP_Roughness);
		G.Out(G.Number(0.3f), TEXT(""), MP_Specular);
		G.Finish();
		return G.Material;
	}

	UMaterialInterface* MakePlant()
	{
		FGraph G(TEXT("M_TerragenPlant"));
		G.Material->TwoSided = true;
		G.Material->SetShadingModel(MSM_TwoSidedFoliage);
		G.Material->bTangentSpaceNormal = false;
		bool bNeedsRecompile = false;
		UMaterialEditingLibrary::SetMaterialUsage(G.Material, MATUSAGE_InstancedStaticMeshes, bNeedsRecompile);
		UMaterialExpression* Vertex = G.Add<UMaterialExpressionVertexColor>();
		UMaterialExpression* Random = G.Add<UMaterialExpressionPerInstanceRandom>();

		// Every plant is a slightly different shade
		UMaterialExpression* Tint = G.Code(TEXT("const float Other = frac(Random * 57.31);\nreturn pow(max(Paint, 0.001), 2.2) * lerp(0.84, 1.14, Random) * lerp(float3(1.07, 1, 0.9), float3(0.95, 1, 1.05), Other);"), CMOT_Float3, {TEXT("Paint"), TEXT("Random")});
		G.Link(Vertex, TEXT(""), Tint, TEXT("Paint"));
		G.Link(Random, TEXT(""), Tint, TEXT("Random"));
		G.Out(Tint, TEXT(""), MP_BaseColor);
		G.Out(G.Number(0.92f), TEXT(""), MP_Roughness);
		G.Out(G.Number(0.1f), TEXT(""), MP_Specular);
		// Leaves are lit as part of the whole crown, from whichever side they are seen. But Lumen takes a surface that faces
		// away from you for the inside of something, and leaves it black. So turn those until they just face you, and let the
		// light on their other side shine through.
		UMaterialExpression* Facing = G.Code(
			TEXT("const float3 Outward = normalize(Crown);\n")
			TEXT("const float Turn = max(0.1 - dot(Outward, Eye), 0);\n")
			TEXT("Through = Leaf * saturate(Turn);\n")
			TEXT("return normalize(Outward + Eye * Turn);"),
			CMOT_Float3, {TEXT("Crown"), TEXT("Eye"), TEXT("Leaf")}, {{TEXT("Through"), CMOT_Float3}});
		G.Link(G.Add<UMaterialExpressionVertexNormalWS>(), TEXT(""), Facing, TEXT("Crown"));
		G.Link(G.Add<UMaterialExpressionCameraVectorWS>(), TEXT(""), Facing, TEXT("Eye"));
		G.Link(Tint, TEXT(""), Facing, TEXT("Leaf"));
		G.Out(Facing, TEXT(""), MP_Normal);
		G.Out(Facing, TEXT("Through"), MP_SubsurfaceColor);

		// Wind, and sinking into the ground at the end of the draw distance instead of popping
		UMaterialExpression* Sway = G.Code(
			TEXT("const float Phase = Random * 40 + (Place.x + Place.y) * 0.004;\n")
			TEXT("const float Gust = 0.6 + 0.4 * sin(Clock * 0.37 + Random * 3);\n")
			TEXT("const float2 Push = float2(sin(Clock * 1.25 + Phase), cos(Clock * 0.95 + Phase * 1.3)) * 0.65 + float2(sin(Clock * 3.7 + Place.z * 0.05 + Phase), cos(Clock * 4.3 + Place.x * 0.05)) * 0.35;\n")
			TEXT("const float Reach = Paint * (1.5 + 0.011 * max(Place.z, 0)) * Gust * Wind;\n")
			TEXT("return float3(Push * Reach, 0) - Place * (1 - saturate(Fade));"),
			CMOT_Float3, {TEXT("Place"), TEXT("Paint"), TEXT("Random"), TEXT("Clock"), TEXT("Fade"), TEXT("Wind")});
		G.Link(G.Add<UMaterialExpressionPreSkinnedPosition>(), TEXT(""), Sway, TEXT("Place"));
		G.Link(Vertex, TEXT("A"), Sway, TEXT("Paint"));
		G.Link(Random, TEXT(""), Sway, TEXT("Random"));
		G.Link(G.Add<UMaterialExpressionTime>(), TEXT(""), Sway, TEXT("Clock"));
		G.Link(G.Add<UMaterialExpressionPerInstanceFadeAmount>(), TEXT(""), Sway, TEXT("Fade"));
		UMaterialExpressionScalarParameter* Wind = G.Add<UMaterialExpressionScalarParameter>();
		Wind->ParameterName = TEXT("Wind");
		Wind->DefaultValue = 1;
		G.Link(Wind, TEXT(""), Sway, TEXT("Wind"));
		G.Out(G.Turn(Sway, TEXT(""), TRANSFORMSOURCE_Instance, TRANSFORM_World), TEXT(""), MP_WorldPositionOffset);
		G.Finish();
		return G.Material;
	}

	UMaterialInterface* MakeRock()
	{
		const auto Load = [](const TCHAR* Rock, const TCHAR* Kind) { return LoadObject<UTexture2D>(nullptr, *FString::Printf(TEXT("/Terragen/Textures/T_%s_%s.T_%s_%s"), Rock, Kind, Rock, Kind)); };
		FGraph G(TEXT("M_TerragenRock"));
		bool bNeedsRecompile = false;
		UMaterialEditingLibrary::SetMaterialUsage(G.Material, MATUSAGE_InstancedStaticMeshes, bNeedsRecompile);
		const auto Texture = [&](const TCHAR* Kind, EMaterialSamplerType Type)
		{
			UMaterialExpressionTextureSampleParameter2D* E = G.Add<UMaterialExpressionTextureSampleParameter2D>();
			E->ParameterName = Kind;
			E->Texture = Load(TEXT("PaleRock"), Kind);
			E->SamplerType = Type;
			return E;
		};
		UMaterialExpression* Vertex = G.Add<UMaterialExpressionVertexColor>();
		UMaterialExpressionVectorParameter* Moss = G.Add<UMaterialExpressionVectorParameter>();
		Moss->ParameterName = TEXT("Moss");
		Moss->DefaultValue = FLinearColor(0.115f, 0.14f, 0.052f);
		UMaterialExpression* Tint = G.Code(
			TEXT("const float Bright = dot(Stone, float3(0.3, 0.6, 0.1));\n")
			TEXT("const float Grown = smoothstep(0.25, 0.6, Paint.a * 1.4 - Bright * 0.9);\n")
			TEXT("return lerp(Stone * Paint.r * 2 * lerp(0.85, 1.12, Random), Moss * (0.6 + Bright * 2), Grown);"),
			CMOT_Float3, {TEXT("Stone"), TEXT("Paint"), TEXT("Moss"), TEXT("Random")});
		G.Link(Texture(TEXT("Color"), SAMPLERTYPE_Color), TEXT("RGB"), Tint, TEXT("Stone"));
		G.Link(G.Join(Vertex, TEXT(""), Vertex, TEXT("A")), TEXT(""), Tint, TEXT("Paint"));
		G.Link(Moss, TEXT("RGB"), Tint, TEXT("Moss"));
		G.Link(G.Add<UMaterialExpressionPerInstanceRandom>(), TEXT(""), Tint, TEXT("Random"));
		G.Out(Tint, TEXT(""), MP_BaseColor);
		G.Out(Texture(TEXT("Normal"), SAMPLERTYPE_Normal), TEXT("RGB"), MP_Normal);
		G.Out(G.Number(0.9f), TEXT(""), MP_Roughness);
		G.Out(G.Number(0.18f), TEXT(""), MP_Specular);
		G.Finish();
		return G.Material;
	}

	UMaterialInterface* MakeDarkRock(UMaterialInterface* Rock)
	{
		UMaterialInstanceConstant* Dark = MakeAsset<UMaterialInstanceConstant>(TEXT("Materials"), TEXT("MI_TerragenDarkRock"));
		Dark->SetParentEditorOnly(Rock);
		Dark->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Color")), LoadObject<UTexture2D>(nullptr, TEXT("/Terragen/Textures/T_DarkRock_Color.T_DarkRock_Color")));
		Dark->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Normal")), LoadObject<UTexture2D>(nullptr, TEXT("/Terragen/Textures/T_DarkRock_Normal.T_DarkRock_Normal")));
		Dark->PostEditChange();
		Keep(Dark);
		return Dark;
	}

	// ------------------------------------------------------------ Meshes

	UStaticMesh* ReadMesh(const FString& File, TConstArrayView<UMaterialInterface*> Materials)
	{
		UStaticMesh* Mesh = MakeAsset<UStaticMesh>(TEXT("Meshes"), TEXT("SM_") + FPaths::GetBaseFilename(File));
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *File))
		{
			GAllGood = false;
			return Mesh;
		}
		FBufferReader Ar(Bytes.GetData(), Bytes.Num(), false);
		Mesh->PreEditChange(nullptr);
		int32 Levels = 0;
		Ar << Levels;
		Mesh->SetNumSourceModels(Levels);
		for (int32 L = 0; L < Levels; ++L)
		{
			int32 NumPoints = 0, NumTriangles = 0;
			Ar << NumPoints << NumTriangles;
			TArray<FVector3f> Points, Normals;
			TArray<FColor> Colors;
			TArray<int32> Corners;
			Points.SetNumUninitialized(NumPoints);
			Normals.SetNumUninitialized(NumPoints);
			Colors.SetNumUninitialized(NumPoints);
			Corners.SetNumUninitialized(NumTriangles * 3);
			Ar.Serialize(Points.GetData(), NumPoints * sizeof(FVector3f));
			Ar.Serialize(Normals.GetData(), NumPoints * sizeof(FVector3f));
			Ar.Serialize(Colors.GetData(), NumPoints * 4);
			Ar.Serialize(Corners.GetData(), Corners.Num() * 4);

			FMeshDescription& D = *Mesh->CreateMeshDescription(L);
			FStaticMeshAttributes A(D);
			A.Register();
			const FPolygonGroupID Group = D.CreatePolygonGroup();
			A.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Plant");
			TArray<FVertexID> Vertices;
			for (const FVector3f& P : Points)
			{
				Vertices.Add(D.CreateVertex());
				A.GetVertexPositions()[Vertices.Last()] = P;
			}
			for (int32 T = 0; T < NumTriangles; ++T)
			{
				// Rocks take their texture from whichever side a triangle faces most
				const FVector3f P[3] = {Points[Corners[T * 3]], Points[Corners[T * 3 + 1]], Points[Corners[T * 3 + 2]]};
				const FVector3f Face = ((P[1] - P[0]) ^ (P[2] - P[0])).GetAbs();
				const bool bTop = Face.Z >= Face.X && Face.Z >= Face.Y, bX = Face.X > Face.Y;
				const FVector3f AxisU = !bTop && bX ? FVector3f(0, 1, 0) : FVector3f(1, 0, 0), AxisV = bTop ? FVector3f(0, 1, 0) : FVector3f(0, 0, -1);
				FVertexInstanceID Corner[3];
				for (int32 K = 0; K < 3; ++K)
				{
					const int32 I = Corners[T * 3 + K];
					const FVector3f N = Normals[I];
					const FVector3f Tangent = (AxisU - N * (AxisU | N)).GetSafeNormal(UE_SMALL_NUMBER, FVector3f(0, 0, 1));
					Corner[K] = D.CreateVertexInstance(Vertices[I]);
					A.GetVertexInstanceNormals()[Corner[K]] = N;
					A.GetVertexInstanceTangents()[Corner[K]] = Tangent;
					A.GetVertexInstanceBinormalSigns()[Corner[K]] = ((N ^ Tangent) | AxisV) < 0 ? -1.f : 1.f;
					// The file holds red first. Mesh descriptions keep linear colours, which the engine turns back into these bytes.
					A.GetVertexInstanceColors()[Corner[K]] = FVector4f(FLinearColor::FromSRGBColor(FColor(Colors[I].B, Colors[I].G, Colors[I].R, Colors[I].A)));
					A.GetVertexInstanceUVs().Set(Corner[K], 0, FVector2f(Points[I] | AxisU, Points[I] | AxisV) / 250);
				}
				D.CreateTriangle(Group, {Corner[0], Corner[1], Corner[2]});
			}
			Mesh->CommitMeshDescription(L);
			FStaticMeshSourceModel& Model = Mesh->GetSourceModel(L);
			Model.BuildSettings.bRecomputeNormals = false;
			Model.BuildSettings.bRecomputeTangents = false;
			Model.BuildSettings.bGenerateLightmapUVs = false;
			Model.BuildSettings.bRemoveDegenerates = false;
			Model.BuildSettings.bBuildReversedIndexBuffer = false;
			Model.ReductionSettings.PercentTriangles = 1;
			const float Screen[] = {1, 0.38f, 0.16f, 0.06f};
			Model.ScreenSize = Screen[FMath::Min(L, 3)];
		}
		Mesh->SetAutoComputeLODScreenSize(false);
		Mesh->bGenerateMeshDistanceField = false;
		Mesh->GetNaniteSettings().bEnabled = false;
		Mesh->SetLightingGuid();
		Mesh->CreateBodySetup();
		UBodySetup* Body = Mesh->GetBodySetup();
		Body->RemoveSimpleCollision();
		int32 Kind = 0;
		Ar << Kind;
		if (Kind == 1)
		{
			float Radius = 0, Height = 0;
			Ar << Radius << Height;
			FKSphylElem Capsule(Radius, FMath::Max(Height - Radius * 2, 1.f));
			Capsule.Center = FVector(0, 0, Height / 2);
			Body->AggGeom.SphylElems.Add(Capsule);
		}
		else if (Kind == 2)
		{
			int32 Count = 0;
			Ar << Count;
			FKConvexElem Hull;
			for (int32 I = 0; I < Count; ++I)
			{
				FVector3f P;
				Ar << P;
				Hull.VertexData.Add(FVector(P));
			}
			Hull.UpdateElemBox();
			Body->AggGeom.ConvexElems.Add(Hull);
		}
		int32 Material = 0;
		Ar << Material;
		Mesh->SetStaticMaterials({FStaticMaterial(Materials[Material], TEXT("Plant"), TEXT("Plant"))});
		// People bump into the simple shape. A coarse copy of the whole plant is there for tracing, so that a camera can tell when leaves are in the way.
		Body->CollisionTraceFlag = Kind ? CTF_UseDefault : CTF_UseSimpleAsComplex;
		Mesh->LODForCollision = FMath::Min(1, Mesh->GetNumSourceModels() - 1);
		Body->InvalidatePhysicsData();
		Body->CreatePhysicsMeshes();
		Mesh->PostEditChange();
		Keep(Mesh);
		return Mesh;
	}

	// ------------------------------------------------------------ Biomes

	struct FBiomeMaker
	{
		UTerragenBiome* Biome;
		TMap<FString, UStaticMesh*>& Meshes;

		FTerragenSurface Surface(const TCHAR* Name, float Size) const
		{
			FTerragenSurface S;
			const auto Texture = [&](const TCHAR* Kind) { return LoadObject<UTexture2D>(nullptr, *FString::Printf(TEXT("/Terragen/Textures/T_%s_%s.T_%s_%s"), Name, Kind, Name, Kind)); };
			S.BaseColor = Texture(TEXT("Color"));
			S.Normal = Texture(TEXT("Normal"));
			S.Packed = Texture(TEXT("ORH"));
			S.TileSize = Size;
			return S;
		}
		FTerragenScatter& Add(const TCHAR* Mesh, ETerragenLayer Layer, float Share, float Spacing = 0)
		{
			FTerragenScatter& S = Biome->Scatter.AddDefaulted_GetRef();
			S.Mesh = Meshes.FindRef(Mesh);
			GAllGood &= !S.Mesh.IsNull();
			S.Layer = Layer;
			S.Share = Share;
			S.Spacing = Spacing;
			return S;
		}
		void Tree(const TCHAR* Mesh, float Share, float Spacing, float Trunk)
		{
			FTerragenScatter& S = Add(Mesh, ETerragenLayer::Tall, Share, Spacing);
			S.Slope = FFloatInterval(0, 34);
			S.ShoreDistance = FFloatInterval(2.5f, 100000);
			S.BlockRadius = Trunk;
			S.Scale = FFloatInterval(0.75f, 1.2f);
			S.Sink = 10;
		}
		void Bush(const TCHAR* Mesh, float Share, float Spacing)
		{
			FTerragenScatter& S = Add(Mesh, ETerragenLayer::WaistHigh, Share, Spacing);
			S.Slope = FFloatInterval(0, 38);
			S.bBlocksWalking = S.bCollision = false;
			S.Upright = 0.6f;
			S.DrawDistance = 80;
			S.Clumping = 0.6f;
		}
		void Rock(const TCHAR* Mesh, float Share, float Spacing, float Radius)
		{
			FTerragenScatter& S = Add(Mesh, ETerragenLayer::Rock, Share, Spacing);
			S.Slope = FFloatInterval(0, 50);
			S.ShoreDistance = FFloatInterval(-0.5f, 100000);
			S.BlockRadius = Radius;
			S.Scale = FFloatInterval(0.5f, 1.3f);
			S.Upright = 0.2f;
			S.Sink = 14;
			S.DrawDistance = 160;
			S.Clumping = 0.6f;
		}
		void Cover(const TCHAR* Mesh, float Share, float Clumping = 0.3f)
		{
			FTerragenScatter& S = Add(Mesh, ETerragenLayer::GroundCover, Share);
			S.Slope = FFloatInterval(0, 37);
			S.bBlocksWalking = S.bCollision = S.bCastShadow = false;
			S.Scale = FFloatInterval(0.65f, 1.25f);
			S.Upright = 0.4f;
			S.Sink = 2;
			S.DrawDistance = 35;
			S.Clumping = Clumping;
		}
	};

	void MakeBiome(const TCHAR* Name, const TCHAR* Title, TMap<FString, UStaticMesh*>& Meshes, TFunctionRef<void(FBiomeMaker&, UTerragenBiome&)> Fill)
	{
		UTerragenBiome* Biome = MakeAsset<UTerragenBiome>(TEXT("Biomes"), Name);
		Biome->DisplayName = FText::FromString(Title);
		Biome->Scatter.Reset();
		FBiomeMaker Maker{Biome, Meshes};
		Fill(Maker, *Biome);
		Keep(Biome);
	}
}

bool TerragenDev::BuildContent(const FString& Source, const FString& Tools)
{
	GAllGood = true;
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *Source, TEXT("*"));
	Files.Sort();
	UTexture2D* Noise = nullptr;
	UTexture2D* Waves = nullptr;
	for (const FString& File : Files)
	{
		if (File.EndsWith(TEXT(".jpg")) || File.EndsWith(TEXT(".png")))
		{
			UTexture2D* Texture = ImportTexture(Source / File, File.Contains(TEXT("_Color")));
			Noise = File == TEXT("Noise.png") ? Texture : Noise;
			Waves = File == TEXT("Waves.png") ? Texture : Waves;
		}
	}
	MakeGround(Tools, Noise);
	MakeWater(Tools, Waves);
	UMaterialInterface* Rock = MakeRock();
	UMaterialInterface* const Materials[] = {MakePlant(), Rock, MakeDarkRock(Rock)};
	TMap<FString, UStaticMesh*> Meshes;
	for (const FString& File : Files)
	{
		if (File.EndsWith(TEXT(".mesh")))
		{
			Meshes.Add(FPaths::GetBaseFilename(File), ReadMesh(Source / File, Materials));
		}
	}

	MakeBiome(TEXT("Meadow"), TEXT("Meadow"), Meshes, [](FBiomeMaker& M, UTerragenBiome& B)
	{
		B.MapColor = FLinearColor(0.33f, 0.36f, 0.19f);
		B.Temperature = FFloatInterval(0.4f, 0.95f);
		B.Moisture = FFloatInterval(0.1f, 0.6f);
		B.Ground = M.Surface(TEXT("MeadowGrass"), 2.5f);
		B.Ground.Saturation = 0.78f;
		B.Cliff = M.Surface(TEXT("PaleRock"), 4);
		B.Shore = M.Surface(TEXT("ShoreSand"), 2.5f);
		B.Trees = 0.12f;
		B.Bushes = 0.8f;
		B.Rocks = 0.12f;
		B.GroundCover = 700;
		M.Tree(TEXT("BroadleafTreeC"), 3, 4, 0.2f);
		M.Tree(TEXT("BroadleafTreeA"), 1, 7, 0.35f);
		M.Bush(TEXT("LeafyBush"), 1, 1.6f);
		M.Bush(TEXT("LowShrub"), 2, 1.1f);
		M.Rock(TEXT("BoulderA"), 1, 3, 0.85f);
		M.Rock(TEXT("BoulderB"), 2, 2, 0.55f);
		M.Cover(TEXT("GrassTuft"), 10);
		M.Cover(TEXT("DryGrassTuft"), 4, 0.6f);
		M.Cover(TEXT("MeadowFlowers"), 1.6f, 0.7f);
	});
	MakeBiome(TEXT("BroadleafForest"), TEXT("Broadleaf Forest"), Meshes, [](FBiomeMaker& M, UTerragenBiome& B)
	{
		B.MapColor = FLinearColor(0.2f, 0.27f, 0.12f);
		B.Temperature = FFloatInterval(0.35f, 1);
		B.Moisture = FFloatInterval(0.35f, 1);
		B.WalkingEffort = 1.1f;
		B.Ground = M.Surface(TEXT("ForestFloor"), 2.5f);
		B.Ground.Saturation = 0.78f;
		B.Cliff = M.Surface(TEXT("PaleRock"), 4);
		B.Shore = M.Surface(TEXT("RiverGravel"), 2.5f);
		B.Trees = 2.2f;
		B.Bushes = 3;
		B.Rocks = 0.2f;
		B.GroundCover = 220;
		M.Tree(TEXT("BroadleafTreeA"), 3, 3.6f, 0.35f);
		M.Tree(TEXT("BroadleafTreeB"), 3, 3.4f, 0.4f);
		M.Tree(TEXT("BroadleafTreeC"), 2, 2.4f, 0.2f);
		M.Bush(TEXT("LeafyBush"), 2, 1.4f);
		M.Bush(TEXT("LowShrub"), 1, 1);
		M.Rock(TEXT("BoulderA"), 1, 3, 0.85f);
		M.Rock(TEXT("BoulderB"), 2, 2, 0.55f);
		M.Cover(TEXT("Fern"), 3, 0.6f);
		M.Cover(TEXT("GrassTuft"), 5, 0.5f);
	});
	MakeBiome(TEXT("PineHighlands"), TEXT("Pine Highlands"), Meshes, [](FBiomeMaker& M, UTerragenBiome& B)
	{
		B.MapColor = FLinearColor(0.15f, 0.21f, 0.16f);
		B.Temperature = FFloatInterval(0, 0.45f);
		B.WalkingEffort = 1.15f;
		B.Ground = M.Surface(TEXT("PineNeedles"), 2.5f);
		B.Ground.Saturation = 0.78f;
		B.Cliff = M.Surface(TEXT("DarkRock"), 4);
		B.Shore = M.Surface(TEXT("RiverGravel"), 2.5f);
		B.Trees = 2.4f;
		B.Bushes = 1.6f;
		B.Rocks = 0.6f;
		B.GroundCover = 180;
		M.Tree(TEXT("PineTreeA"), 3, 3, 0.35f);
		M.Tree(TEXT("PineTreeB"), 3, 2.6f, 0.3f);
		M.Tree(TEXT("PineTreeC"), 2, 1.8f, 0.18f);
		M.Bush(TEXT("LowShrub"), 1, 1);
		M.Rock(TEXT("DarkBoulder"), 2, 3.4f, 1.05f);
		M.Rock(TEXT("BoulderB"), 3, 2, 0.55f);
		M.Cover(TEXT("DryGrassTuft"), 5, 0.6f);
		M.Cover(TEXT("Fern"), 1, 0.7f);
		M.Cover(TEXT("Pebbles"), 1, 0.6f);
	});
	return GAllGood;
}

#endif

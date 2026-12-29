#include "TerragenDevCommandlet.h"

#include "TerragenDevTools.h"

#if WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Engine/StaticMesh.h"
#include "Misc/PackageName.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "TerragenBiome.h"
#include "TerragenBiomeFolders.h"
#include "TerragenEditorSettings.h"

FTerragenGeneratorInput TerragenDev::StandInInput(int32 Seed, float Radius)
{
	FTerragenGeneratorInput In;
	In.Settings.Seed = Seed;
	In.Settings.Radius = Radius;
	FTerragenGeneratorBiome Forest;
	Forest.Name = TEXT("Forest");
	Forest.Temperature = FFloatInterval(0.35f, 1);
	Forest.Slices[0] = 0;
	Forest.Slices[1] = 1;
	Forest.Slices[2] = 2;
	FTerragenGeneratorBiome Pines;
	Pines.Name = TEXT("Pines");
	Pines.Temperature = FFloatInterval(0, 0.45f);
	Pines.Slices[0] = 3;
	Pines.Slices[1] = 4;
	Pines.Slices[2] = 5;
	In.Biomes = {Forest, Pines};
	for (int32 B = 0; B < 2; ++B)
	{
		FTerragenGeneratorPlant Tree;
		Tree.Type.Biome = B;
		Tree.Type.BlockRadius = 40;
		Tree.Type.MinScale = 0.8f;
		Tree.Type.MaxScale = 1.2f;
		Tree.Density = 0.02f;
		Tree.Spacing = 3.5f;
		Tree.Slope = FFloatInterval(0, 32);
		Tree.ShoreDistance = FFloatInterval(2, 100000);
		Tree.Clumping = 0.4f;
		In.Plants.Add(Tree);
		FTerragenGeneratorPlant Rock = Tree;
		Rock.Type.Layer = ETerragenLayer::Rock;
		Rock.Type.BlockRadius = 120;
		Rock.Density = 0.004f;
		Rock.Spacing = 4;
		Rock.Slope = FFloatInterval(0, 40);
		Rock.ShoreDistance = FFloatInterval(-1, 100000);
		In.Plants.Add(Rock);
		FTerragenGeneratorPlant Bush = Tree;
		Bush.Type.Layer = ETerragenLayer::WaistHigh;
		Bush.Type.BlockRadius = 0;
		Bush.Density = 0.05f;
		Bush.Spacing = 1;
		In.Plants.Add(Bush);
	}
	return In;
}

void TerragenDev::DrawMaps(const FTerragenPlanetData& Data, const FTerragenGeneratorInput& Input, const FString& PathAndName)
{
	constexpr int32 W = 1800, H = 900;
	FImage Land(W, H, ERawImageFormat::BGRA8, EGammaSpace::sRGB), Walk(W, H, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	const TArrayView64<FColor> LandPixels = Land.AsBGRA8(), WalkPixels = Walk.AsBGRA8();
	const FLinearColor BiomeColors[] = {FLinearColor(0.30f, 0.36f, 0.16f), FLinearColor(0.16f, 0.24f, 0.18f), FLinearColor(0.42f, 0.38f, 0.22f), FLinearColor(0.4f, 0.4f, 0.4f)};
	const auto DirOf = [&](double X, double Y)
	{
		const double Lon = (X / W * 2 - 1) * UE_DOUBLE_PI, Lat = (0.5 - Y / H) * UE_DOUBLE_PI;
		return FVector(FMath::Cos(Lat) * FMath::Cos(Lon), FMath::Cos(Lat) * FMath::Sin(Lon), FMath::Sin(Lat));
	};
	ParallelFor(H, [&](int32 Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			const FVector Dir = DirOf(X + 0.5, Y + 0.5);
			const FTerragenHit Hit = Data.Sample(Dir);
			const int32 Cell = Data.Grid.CellIndex(Hit.Face, Hit.X, Hit.Y);
			const FVector East = FVector(-Dir.Y, Dir.X, 0).GetSafeNormal(), North = Dir ^ East;
			const float Light = float(FMath::Clamp((Hit.Normal | (Dir * 0.7 - East * 0.5 + North * 0.5).GetSafeNormal()), 0.0, 1.0));
			const uint8 Biome = Data.CellBiome[Cell];
			FLinearColor C = Biome == FTerragenPlanetData::NoBiome ? FLinearColor(0.5f, 0.45f, 0.3f) : BiomeColors[Biome % UE_ARRAY_COUNT(BiomeColors)];
			const float Slope = float(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Hit.Normal | Dir, -1.0, 1.0))));
			C = FMath::Lerp(C, FLinearColor(0.35f, 0.33f, 0.3f), FMath::Clamp((Slope - 32) / 10, 0.f, 1.f));
			C *= 0.25f + 0.95f * Light;
			if (Hit.bWater)
			{
				const float Depth = (Hit.WaterAltitude - Hit.Altitude) / 100;
				C = FMath::Lerp(FLinearColor(0.12f, 0.3f, 0.42f), FLinearColor(0.02f, 0.06f, 0.16f), FMath::Clamp(Depth / 5, 0.f, 1.f));
			}
			LandPixels[Y * W + X] = C.ToFColor(true);

			int32 F, CX, CY;
			Data.Grid.SplitCell(Cell, F, CX, CY);
			const FTerragenWalkChunk& Chunk = *Data.Walk[Data.Grid.LeafOfCell(F, CX, CY)];
			const int32 I = ((CY & 63) << 6) + (CX & 63);
			FColor WC;
			if (Chunk.Flags[I] & uint8(ETerragenWalkFlags::DeepWater)) { WC = FColor(40, 70, 140); }
			else if (Chunk.Flags[I] & uint8(ETerragenWalkFlags::TooSteep)) { WC = FColor(90, 40, 40); }
			else if (Chunk.Flags[I] & uint8(ETerragenWalkFlags::BlockedByVegetation)) { WC = FColor(20, 20, 20); }
			else if (Chunk.Flags[I] & uint8(ETerragenWalkFlags::Isolated)) { WC = FColor(200, 0, 200); }
			else if (Chunk.Flags[I] & uint8(ETerragenWalkFlags::ShallowWater)) { WC = FColor(90, 170, 220); }
			else
			{
				const uint32 Hue = TerragenHash::Of(Chunk.Region[I], 5);
				WC = Chunk.Region[I] == 1 ? FColor(120, 160 - FMath::Min<int32>(Chunk.Cost[I], 60), 90) : FColor(160 + Hue % 90, 120 + (Hue >> 8) % 100, 60);
			}
			WalkPixels[Y * W + X] = WC;
		}
	});
	FImageUtils::SaveImageByExtension(*(PathAndName + TEXT("_land.png")), Land);
	FImageUtils::SaveImageByExtension(*(PathAndName + TEXT("_walk.png")), Walk);
}

#endif

int32 UTerragenDevCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	FString Action, Out = FPaths::ProjectSavedDir();
	FParse::Value(*Params, TEXT("Action="), Action);
	FParse::Value(*Params, TEXT("Out="), Out);
	int32 Seed = 1;
	float Radius = 250;
	FParse::Value(*Params, TEXT("Seed="), Seed);
	FParse::Value(*Params, TEXT("Radius="), Radius);
	if (Action == TEXT("Map"))
	{
		FTerragenGeneratorInput Input = TerragenDev::StandInInput(Seed, Radius);
		FParse::Value(*Params, TEXT("Sea="), Input.Settings.WaterCoverage);
		FParse::Value(*Params, TEXT("Rugged="), Input.Settings.Ruggedness);
		FParse::Value(*Params, TEXT("Erosion="), Input.Settings.Erosion);
		FParse::Value(*Params, TEXT("Relief="), Input.Settings.Relief);
		const FTerragenGeneratorResult Result = TerragenGenerator::Run(Input, [](float, const TCHAR*) { return true; });
		for (const FString& Line : Result.Facts) { UE_LOG(LogTerragen, Display, TEXT("FACT %s"), *Line); }
		for (const FString& Line : Result.Warnings) { UE_LOG(LogTerragen, Display, TEXT("WARN %s"), *Line); }
		for (const FString& Line : Result.Errors) { UE_LOG(LogTerragen, Display, TEXT("FAIL %s"), *Line); }
		if (Result.Data)
		{
			UE_LOG(LogTerragen, Display, TEXT("HASH %016llx"), Result.Data->ComputeHash());
			TerragenDev::DrawMaps(*Result.Data, Input, Out / FString::Printf(TEXT("seed%d"), Seed));
		}
		return Result.Data ? 0 : 1;
	}
	if (Action == TEXT("Content"))
	{
		FString Source, Tools;
		FParse::Value(*Params, TEXT("Source="), Source);
		FParse::Value(*Params, TEXT("Tools="), Tools);
		return TerragenDev::BuildContent(Source, Tools) ? 0 : 1;
	}
	if (Action == TEXT("TestMap"))
	{
		FString Planet, Map;
		FParse::Value(*Params, TEXT("Planet="), Planet);
		FParse::Value(*Params, TEXT("Map="), Map);
		return TerragenDev::MakeTestMap(Planet, Map) ? 0 : 1;
	}
	if (Action == TEXT("Biome"))
	{
		// Makes a biome out of asset packs that stay where they are: -Name="Deciduous Forest" -Link=/Game/PackA+/Game/PackB
		FString Name, Links;
		FParse::Value(*Params, TEXT("Name="), Name);
		FParse::Value(*Params, TEXT("Link="), Links);
		FText Problem;
		UTerragenBiome* Biome = TerragenBiomeFolders::Get(GetDefault<UTerragenEditorSettings>()->BiomeFolder.Path / Name.Replace(TEXT(" "), TEXT("_")));
		Biome = Biome ? Biome : TerragenBiomeFolders::Create(Name, Problem);
		if (!Biome)
		{
			UE_LOG(LogTerragen, Error, TEXT("%s"), *Problem.ToString());
			return 1;
		}
		TArray<FString> Folders, Notes;
		Links.ParseIntoArray(Folders, TEXT("+"));
		Biome->LinkedFolders.Reset();
		for (const FString& Folder : Folders)
		{
			Biome->LinkedFolders.AddDefaulted_GetRef().Path = Folder;
		}
		TerragenBiomeFolders::Save(Biome);
		// Meshes to copy into its Trees folder
		FString Trees;
		TArray<FString> Copies;
		FParse::Value(*Params, TEXT("Trees="), Trees);
		Trees.ParseIntoArray(Copies, TEXT("+"));
		IAssetRegistry::GetChecked().ScanPathsSynchronous({TEXT("/Terragen")});
		for (const FString& Tree : Copies)
		{
			const FString To = FPackageName::GetLongPackagePath(Biome->GetPackage()->GetName()) / TEXT("Trees") / FPaths::GetBaseFilename(Tree);
			if (!FPackageName::DoesPackageExist(To))
			{
				TerragenBiomeFolders::Save(GEditor->GetEditorSubsystem<UEditorAssetSubsystem>()->DuplicateAsset(Tree, To));
			}
		}
		TerragenBiomeFolders::Scan(FPackageName::GetLongPackagePath(Biome->GetPackage()->GetName()), Notes);
		for (const FString& Note : Notes) { UE_LOG(LogTerragen, Display, TEXT("NOTE %s"), *Note); }
		UE_LOG(LogTerragen, Display, TEXT("BIOME per 100 m2: %.2f trees, %.2f bushes, %.2f rocks, %.0f ground cover"), Biome->Trees, Biome->Bushes, Biome->Rocks, Biome->GroundCover);
		for (const FTerragenScatter& S : Biome->Scatter)
		{
			const UStaticMesh* Mesh = S.Mesh.LoadSynchronous();
			UE_LOG(LogTerragen, Display, TEXT("MESH %-44s %-11s spacing %.1f, blocks %.2f m, sink %.0f cm, seen from %.0f m, level %d of %d, %d triangles, %.1f m tall"), *S.Mesh.GetAssetName(), *UEnum::GetDisplayValueAsText(S.Layer).ToString(), S.Spacing, S.bBlocksWalking ? S.BlockRadius : 0.f, S.Sink, S.DrawDistance,
				S.FirstDetailLevel, Mesh->GetNumLODs(), Mesh->GetNumTriangles(S.FirstDetailLevel), Mesh->GetBoundingBox().GetSize().Z / 100);
		}
		return 0;
	}
	UE_LOG(LogTerragen, Error, TEXT("Unknown action '%s'"), *Action);
#endif
	return 1;
}

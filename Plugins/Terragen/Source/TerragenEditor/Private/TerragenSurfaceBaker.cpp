#include "TerragenSurfaceBaker.h"

#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "IMaterialBakingModule.h"
#include "ImageCore.h"
#include "MaterialBakingStructures.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "TerragenPlanetData.h"

namespace
{
	/** Everything known about one surface, one value per pixel */
	struct FPixels
	{
		TArray<FLinearColor> Color;
		TArray<FVector2f> Normal;
		TArray<float> Roughness, Occlusion, Height;
	};

	/** Reads a texture's original image at the wanted size. Data maps are read as plain numbers whatever their colour setting. */
	bool Read(const TSoftObjectPtr<UTexture2D>& Ptr, int32 Size, bool bColor, FImage& Out)
	{
		UTexture2D* Texture = Ptr.LoadSynchronous();
		FImage Source;
		if (!Texture || !Texture->Source.IsValid() || !Texture->Source.GetMipImage(Source, 0))
		{
			return false;
		}
		const bool bEightBit = Source.Format == ERawImageFormat::BGRA8 || Source.Format == ERawImageFormat::G8;
		Source.GammaSpace = bColor && bEightBit && Texture->SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear;
		Out.Init(Size, Size, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
		FImageCore::ResizeImage(Source, Out);
		return true;
	}

	TArray<float> Channel(const FImage& Image, int32 Index)
	{
		const TArrayView64<const FLinearColor> Pixels = Image.AsRGBA32F();
		TArray<float> Out;
		Out.SetNumUninitialized(Pixels.Num());
		for (int32 I = 0; I < Out.Num(); ++I)
		{
			Out[I] = Pixels[I].Component(Index);
		}
		return Out;
	}

	/** Draws a material onto a flat square and keeps the results. Needs a graphics card. */
	bool BakeMaterial(UMaterialInterface* Material, int32 Size, FPixels& Out)
	{
		if (!Material || !FApp::CanEverRender())
		{
			return false;
		}
		FMaterialData Settings;
		Settings.Material = Material;
		Settings.bPerformBorderSmear = false;
		Settings.bTangentSpaceNormal = true;
		for (const EMaterialProperty P : {MP_BaseColor, MP_Normal, MP_Roughness, MP_AmbientOcclusion})
		{
			Settings.PropertySizes.Add(P, FIntPoint(Size, Size));
		}
		FMeshData Square;
		TArray<FBakeOutput> Baked;
		FModuleManager::LoadModuleChecked<IMaterialBakingModule>("MaterialBaking").BakeMaterials({&Settings}, {&Square}, Baked);
		if (Baked.IsEmpty() || !Baked[0].PropertyData.Contains(MP_BaseColor))
		{
			return false;
		}
		const auto Get = [&](EMaterialProperty P, int32 I, FColor Default)
		{
			// A constant comes back as a single pixel
			const TArray<FColor>* Data = Baked[0].PropertyData.Find(P);
			return !Data || Data->IsEmpty() ? Default : (*Data)[Data->Num() == Size * Size ? I : 0];
		};
		const bool* bLinearColor = Baked[0].PropertyIsLinearColor.Find(MP_BaseColor);
		for (int32 I = 0; I < Size * Size; ++I)
		{
			const FColor C = Get(MP_BaseColor, I, FColor::Black), N = Get(MP_Normal, I, FColor(128, 128, 255));
			Out.Color.Add(bLinearColor && *bLinearColor ? C.ReinterpretAsLinear() : FLinearColor(C));
			Out.Normal.Add(FVector2f(N.R / 127.5f - 1, N.G / 127.5f - 1));
			Out.Roughness.Add(Get(MP_Roughness, I, FColor(220, 220, 220)).R / 255.f);
			Out.Occlusion.Add(Get(MP_AmbientOcclusion, I, FColor::White).R / 255.f);
		}
		return true;
	}

	FPixels Load(const FTerragenSurface& S, const FString& Name, int32 Size, TArray<FString>& Notes)
	{
		FPixels Out;
		const int32 Num = Size * Size;
		FImage Image;
		if (Read(S.BaseColor, Size, true, Image))
		{
			Out.Color.Append(Image.AsRGBA32F().GetData(), Num);
		}
		else if (!S.Material.IsNull() && !BakeMaterial(S.Material.LoadSynchronous(), Size, Out))
		{
			Notes.Add(FString::Printf(TEXT("%s: the material could not be turned into textures here, so a plain colour is used. Generate from the editor window rather than the command line."), *Name));
		}
		if (Out.Color.IsEmpty())
		{
			// Plain colour with soft patches, so it does not look like plastic
			Out.Color.SetNumUninitialized(Num);
			Out.Height.SetNumUninitialized(Num);
			for (int32 I = 0; I < Num; ++I)
			{
				const double A = (I % Size) * UE_DOUBLE_TWO_PI / Size, B = (I / Size) * UE_DOUBLE_TWO_PI / Size;
				const FVector Ring(FMath::Cos(A) + 3, FMath::Sin(A) + FMath::Cos(B), FMath::Sin(B));
				const float N = TerragenHash::Noise(Ring * 2.5, 5) * 0.6f + TerragenHash::Noise(Ring * 9, 6) * 0.3f;
				Out.Color[I] = S.PlainColor * (1 + 0.12f * N);
				Out.Height[I] = 0.5f + 0.4f * N;
			}
		}
		if (Read(S.Normal, Size, false, Image))
		{
			const bool bFlip = S.bFlipNormalGreen;
			const TArrayView64<const FLinearColor> P = Image.AsRGBA32F();
			Out.Normal.SetNumUninitialized(Num);
			for (int32 I = 0; I < Num; ++I)
			{
				Out.Normal[I] = FVector2f(P[I].R * 2 - 1, (P[I].G * 2 - 1) * (bFlip ? -1 : 1));
			}
		}
		if (Read(S.Packed, Size, false, Image))
		{
			const auto Take = [&](int32 Occlusion, int32 Roughness, int32 Height)
			{
				Out.Occlusion = Channel(Image, Occlusion);
				Out.Roughness = Channel(Image, Roughness);
				if (Height != INDEX_NONE)
				{
					Out.Height = Channel(Image, Height);
				}
			};
			switch (S.PackedChannels)
			{
			case ETerragenPacking::OcclusionRoughnessHeight: Take(0, 1, 2); break;
			case ETerragenPacking::OcclusionRoughnessMetallic: Take(0, 1, INDEX_NONE); break;
			case ETerragenPacking::RoughnessOcclusionHeight: Take(1, 0, 2); break;
			case ETerragenPacking::MetallicRoughnessOcclusion: Take(2, 1, INDEX_NONE); break;
			}
		}
		if (Read(S.Roughness, Size, false, Image)) { Out.Roughness = Channel(Image, 0); }
		if (Read(S.Occlusion, Size, false, Image)) { Out.Occlusion = Channel(Image, 0); }
		if (Read(S.Height, Size, false, Image)) { Out.Height = Channel(Image, 0); }

		// ---- Stand-ins for whatever is missing
		if (Out.Height.IsEmpty())
		{
			Out.Height.SetNumUninitialized(Num);
			for (int32 I = 0; I < Num; ++I)
			{
				Out.Height[I] = Out.Color[I].GetLuminance();
			}
		}
		// Stretch heights over the full range, so surfaces from different sources mix evenly
		TArray<float> Sorted = Out.Height;
		Sorted.Sort();
		const float Low = Sorted[Num / 50], Middle = Sorted[Num / 2], High = Sorted[Num - 1 - Num / 50];
		for (float& H : Out.Height)
		{
			H = High - Low < 0.002f ? 0.5f : H < Middle ? 0.5f * (H - Low) / FMath::Max(Middle - Low, 1e-5f) : 0.5f + 0.5f * (H - Middle) / FMath::Max(High - Middle, 1e-5f);
			H = FMath::Clamp(H, 0.f, 1.f);
		}
		if (Out.Normal.IsEmpty())
		{
			Out.Normal.SetNumUninitialized(Num);
			for (int32 I = 0; I < Num; ++I)
			{
				const int32 X = I % Size, Y = I / Size;
				const auto At = [&](int32 PX, int32 PY) { return Out.Height[((PY + Size) % Size) * Size + (PX + Size) % Size]; };
				Out.Normal[I] = FVector2f(At(X - 1, Y) - At(X + 1, Y), At(X, Y - 1) - At(X, Y + 1)) * (Size / 512.f);
			}
		}
		if (Out.Roughness.IsEmpty()) { Out.Roughness.Init(0.88f, Num); }
		if (Out.Occlusion.IsEmpty())
		{
			Out.Occlusion.SetNumUninitialized(Num);
			for (int32 I = 0; I < Num; ++I)
			{
				Out.Occlusion[I] = 0.75f + 0.25f * Out.Height[I];
			}
		}
		return Out;
	}

	void Fill(UTexture2DArray& Texture, int32 Size, int32 Slices, const TArray64<uint8>& Bytes, bool bColor)
	{
		Texture.Modify();
		Texture.PreEditChange(nullptr);
		Texture.Source.Init(Size, Size, Slices, 1, TSF_BGRA8, Bytes.GetData());
		Texture.SRGB = bColor;
		Texture.CompressionSettings = TC_BC7;
		Texture.LODGroup = bColor ? TEXTUREGROUP_World : TEXTUREGROUP_WorldNormalMap;
		Texture.MipGenSettings = TMGS_SimpleAverage;
		Texture.AddressX = TA_Wrap;
		Texture.AddressY = TA_Wrap;
		Texture.NeverStream = true;
		Texture.PostEditChange();
	}
}

uint8 FTerragenSurfaceBaker::Add(const FTerragenSurface& Surface, const FString& Name)
{
	FString Key;
	FTerragenSurface::StaticStruct()->ExportText(Key, &Surface, nullptr, nullptr, PPF_None, nullptr);
	const int32 Found = Surfaces.IndexOfByPredicate([&Key](const FEntry& E) { return E.Key == Key; });
	return uint8(Found != INDEX_NONE ? Found : Surfaces.Add({Surface, Name, Key}));
}

TArray<float> FTerragenSurfaceBaker::GetTileSizes() const
{
	TArray<float> Out;
	for (const FEntry& E : Surfaces)
	{
		Out.Add(E.Surface.TileSize * 100);
	}
	return Out;
}

void FTerragenSurfaceBaker::Bake(UTexture2DArray& Colors, UTexture2DArray& Normals, int32 Size, TArray<FString>& Notes) const
{
	Size = int32(FMath::RoundUpToPowerOfTwo(uint32(FMath::Clamp(Size, 256, 2048))));
	const int64 Slice = int64(Size) * Size * 4;
	TArray64<uint8> ColorBytes, NormalBytes;
	ColorBytes.SetNumUninitialized(Slice * Surfaces.Num());
	NormalBytes.SetNumUninitialized(Slice * Surfaces.Num());
	const auto Byte = [](float Unit) { return uint8(FMath::Clamp(FMath::RoundToInt32(Unit * 255), 0, 255)); };
	for (int32 K = 0; K < Surfaces.Num(); ++K)
	{
		const FTerragenSurface& S = Surfaces[K].Surface;
		const FPixels P = Load(S, Surfaces[K].Name, Size, Notes);
		uint8* C = ColorBytes.GetData() + Slice * K;
		uint8* N = NormalBytes.GetData() + Slice * K;
		ParallelFor(Size, [&](int32 Y)
		{
			for (int32 I = Y * Size; I < (Y + 1) * Size; ++I)
			{
				FLinearColor Color = P.Color[I];
				const float Grey = Color.GetLuminance();
				Color = (FLinearColor(Grey, Grey, Grey) + (Color - FLinearColor(Grey, Grey, Grey)) * S.Saturation) * S.Brightness * S.Tint;
				const FColor Final = Color.GetClamped().ToFColor(true);
				C[I * 4] = Final.B;
				C[I * 4 + 1] = Final.G;
				C[I * 4 + 2] = Final.R;
				C[I * 4 + 3] = Byte(P.Height[I]);
				const FVector2f XY = P.Normal[I] * S.NormalStrength;
				N[I * 4 + 2] = Byte(XY.X * 0.5f + 0.5f);
				N[I * 4 + 1] = Byte(XY.Y * 0.5f + 0.5f);
				N[I * 4] = Byte(FMath::Max(P.Roughness[I], S.MinRoughness));
				N[I * 4 + 3] = Byte(P.Occlusion[I]);
			}
		});
	}
	Fill(Colors, Size, Surfaces.Num(), ColorBytes, true);
	Fill(Normals, Size, Surfaces.Num(), NormalBytes, false);
}

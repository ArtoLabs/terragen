#include "TerragenPlanetData.h"

#include "Algo/BinarySearch.h"
#include "Hash/xxhash.h"
#include "Misc/Compression.h"

DEFINE_LOG_CATEGORY(LogTerragen);

void FTerragenTileSurfaces::Pack(TConstArrayView<uint8> Planes)
{
	int32 Size = FCompression::CompressMemoryBound(NAME_Oodle, Planes.Num());
	Packed.SetNumUninitialized(Size);
	if (FCompression::CompressMemory(NAME_Oodle, Packed.GetData(), Size, Planes.GetData(), Planes.Num()) && Size < Planes.Num())
	{
		Packed.SetNum(Size);
	}
	else
	{
		Packed = TArray<uint8>(Planes);
	}
	Packed.Shrink();
}

bool FTerragenTileSurfaces::Unpack(TArray<uint8>& OutPlanes) const
{
	const int32 Size = Count * NumWeights;
	if (Packed.Num() == Size)
	{
		OutPlanes = Packed;
		return true;
	}
	OutPlanes.SetNumUninitialized(Size);
	return FCompression::UncompressMemory(NAME_Oodle, OutPlanes.GetData(), Size, Packed.GetData(), Packed.Num());
}

void FTerragenPlanetData::Serialize(FArchive& Ar)
{
	double Radius = Grid.Radius;
	int32 LeafLevel = Grid.LeafLevel;
	Ar << Radius << LeafLevel << Seed << HeightBase << HeightStep << LowestSurface << HighestGround;
	if (Ar.IsLoading())
	{
		Grid = FTerragenGrid(Radius, LeafLevel);
	}
	Heights.BulkSerialize(Ar);
	Water.BulkSerialize(Ar);
	CellBiome.BulkSerialize(Ar);
	CellFlow.BulkSerialize(Ar);

	int32 NumChunks = Walk.Num();
	Ar << NumChunks;
	if (Ar.IsLoading())
	{
		Walk.SetNum(NumChunks);
	}
	for (TSharedPtr<const FTerragenWalkChunk, ESPMode::ThreadSafe>& Chunk : Walk)
	{
		if (Ar.IsLoading())
		{
			TSharedPtr<FTerragenWalkChunk, ESPMode::ThreadSafe> Loaded = MakeShared<FTerragenWalkChunk, ESPMode::ThreadSafe>();
			Ar.Serialize(Loaded.Get(), sizeof(FTerragenWalkChunk));
			Chunk = Loaded;
		}
		else
		{
			Ar.Serialize(const_cast<FTerragenWalkChunk*>(Chunk.Get()), sizeof(FTerragenWalkChunk));
		}
	}

	Ar << Surfaces;
	Items.BulkSerialize(Ar);
	TileItems.BulkSerialize(Ar);
	Ar << Rivers << Lakes;
}

uint64 FTerragenPlanetData::ComputeHash() const
{
	FXxHash64Builder Hash;
	const auto Add = [&Hash](const auto& Array) { Hash.Update(Array.GetData(), Array.Num() * Array.GetTypeSize()); };
	Hash.Update(&Grid.Radius, sizeof(Grid.Radius));
	Hash.Update(&HeightBase, sizeof(HeightBase));
	Hash.Update(&HeightStep, sizeof(HeightStep));
	Add(Heights);
	Add(Water);
	Add(CellBiome);
	Add(CellFlow);
	for (const TSharedPtr<const FTerragenWalkChunk, ESPMode::ThreadSafe>& Chunk : Walk)
	{
		Hash.Update(Chunk.Get(), sizeof(FTerragenWalkChunk));
	}
	for (const FTerragenTileSurfaces& T : Surfaces)
	{
		Hash.Update(T.Ids, sizeof(T.Ids));
		Add(T.Packed);
	}
	Add(Items);
	return Hash.Finalize().Hash;
}

SIZE_T FTerragenPlanetData::GetAllocatedSize() const
{
	SIZE_T Size = Heights.GetAllocatedSize() + Water.GetAllocatedSize() + CellBiome.GetAllocatedSize() + CellFlow.GetAllocatedSize()
		+ Walk.GetAllocatedSize() + Walk.Num() * sizeof(FTerragenWalkChunk) + Surfaces.GetAllocatedSize() + Items.GetAllocatedSize()
		+ TileItems.GetAllocatedSize() + Rivers.GetAllocatedSize() + Lakes.GetAllocatedSize();
	for (const FTerragenTileSurfaces& T : Surfaces)
	{
		Size += T.Packed.GetAllocatedSize();
	}
	for (const FTerragenRiver& R : Rivers)
	{
		Size += R.Points.GetAllocatedSize();
	}
	return Size;
}

FVector FTerragenPlanetData::VertNormal(int32 Face, int32 X, int32 Y, int32 Step) const
{
	const auto At = [this, Face](int32 VX, int32 VY)
	{
		const int32 Side = Grid.FaceVerts();
		const int32 Vert = Grid.VertIndexWrapped(Face, VX, VY);
		const int32 F = Vert / (Side * Side);
		const int32 Rest = Vert - F * Side * Side;
		return Grid.VertDir(F, Rest % Side, Rest / Side) * (Grid.Radius + VertAltitude(Vert));
	};
	const FVector Normal = (At(X + Step, Y) - At(X - Step, Y)) ^ (At(X, Y + Step) - At(X, Y - Step));
	return Normal.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Grid.VertDir(Face, X, Y));
}

FTerragenHit FTerragenPlanetData::Sample(const FVector& Dir, bool bWithNormal) const
{
	FTerragenHit Hit;
	double FX, FY;
	Grid.Locate(Dir, Hit.Face, Hit.X, Hit.Y, FX, FY);

	// Each cell is two triangles that share the corner (0,0) to (1,1) edge
	const int32 A = Grid.VertIndex(Hit.Face, Hit.X, Hit.Y);
	const int32 D = A + Grid.FaceVerts() + 1;
	const bool bLower = FX >= FY;
	const int32 Mid = bLower ? A + 1 : D - 1;
	const float Major = float(bLower ? FX : FY), Minor = float(bLower ? FY : FX);
	const float WA = 1 - Major, WM = Major - Minor, WD = Minor;
	Hit.Altitude = WA * VertAltitude(A) + WM * VertAltitude(Mid) + WD * VertAltitude(D);

	if (Water[A] != NoWater && Water[Mid] != NoWater && Water[D] != NoWater)
	{
		Hit.WaterAltitude = WA * DecodeHeight(Water[A]) + WM * DecodeHeight(Water[Mid]) + WD * DecodeHeight(Water[D]);
		Hit.bNearWater = true;
		Hit.bWater = Hit.WaterAltitude > Hit.Altitude;
	}
	if (bWithNormal)
	{
		const FVector PA = VertPosition(Hit.Face, Hit.X, Hit.Y);
		const FVector PM = VertPosition(Hit.Face, Hit.X + (bLower ? 1 : 0), Hit.Y + (bLower ? 0 : 1));
		const FVector PD = VertPosition(Hit.Face, Hit.X + 1, Hit.Y + 1);
		Hit.Normal = (bLower ? (PM - PA) ^ (PD - PA) : (PD - PA) ^ (PM - PA)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Dir);
	}
	return Hit;
}

int32 FTerragenPlanetData::TileOfItem(int32 Item) const
{
	return Algo::UpperBound(TileItems, Item) - 1;
}

FVector FTerragenPlanetData::ItemDir(const FTerragenItem& I, int32 LeafTile) const
{
	const int32 Face = LeafTile / (Grid.FaceTiles * Grid.FaceTiles);
	const int32 Rest = LeafTile - Face * Grid.FaceTiles * Grid.FaceTiles;
	const double TX = Rest % Grid.FaceTiles + (I.U + 0.5) / 65536, TY = Rest / Grid.FaceTiles + (I.V + 0.5) / 65536;
	return FTerragenGrid::FaceDir(Face, TX * 2 / Grid.FaceTiles - 1, TY * 2 / Grid.FaceTiles - 1);
}

FTransform FTerragenPlanetData::Place(const FVector& Dir, float Yaw, float Scale, const FTerragenPlantType& Type) const
{
	const FTerragenHit Hit = Sample(Dir);
	const FVector Up = FMath::Lerp(Hit.Normal, Dir, double(Type.Upright)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Dir);
	FVector Side, Forward;
	Up.FindBestAxisVectors(Forward, Side);
	const FVector Heading = Forward.RotateAngleAxis(Yaw * 360.0, Up);
	return FTransform(FRotationMatrix::MakeFromZX(Up, Heading).ToQuat(), Dir * (Grid.Radius + Hit.Altitude - Type.Sink * Scale), FVector(Scale));
}

FTransform FTerragenPlanetData::ItemTransform(int32 Item, int32 LeafTile, const FTerragenPlantType& Type) const
{
	return Place(ItemDir(Item, LeafTile), Items[Item].Yaw / 256.f, Type.ScaleOf(Items[Item].Scale), Type);
}

void FTerragenPlanetData::BlockedCells(int32 Item, int32 LeafTile, const FTerragenPlantType& Type, TArray<int32>& Out) const
{
	Grid.CellsInDisc(ItemDir(Item, LeafTile), Type.BlockRadius * Type.ScaleOf(Items[Item].Scale), Out);
}

float TerragenHash::Noise(const FVector& P, uint32 Seed)
{
	const FVector Floor(FMath::FloorToDouble(P.X), FMath::FloorToDouble(P.Y), FMath::FloorToDouble(P.Z));
	const int32 IX = int32(Floor.X), IY = int32(Floor.Y), IZ = int32(Floor.Z);
	const float X = float(P.X - Floor.X), Y = float(P.Y - Floor.Y), Z = float(P.Z - Floor.Z);
	const auto Corner = [&](int32 DX, int32 DY, int32 DZ)
	{
		const float AX = X - DX, AY = Y - DY, AZ = Z - DZ;
		// One of twelve directions towards the edges of a cube
		switch (Of(uint32(IX + DX), uint32(IY + DY), uint32(IZ + DZ), Seed) % 12)
		{
		case 0: return AX + AY;
		case 1: return AX - AY;
		case 2: return -AX + AY;
		case 3: return -AX - AY;
		case 4: return AX + AZ;
		case 5: return AX - AZ;
		case 6: return -AX + AZ;
		case 7: return -AX - AZ;
		case 8: return AY + AZ;
		case 9: return AY - AZ;
		case 10: return -AY + AZ;
		default: return -AY - AZ;
		}
	};
	const auto Fade = [](float T) { return T * T * T * (T * (T * 6 - 15) + 10); };
	const float U = Fade(X), V = Fade(Y), W = Fade(Z);
	return FMath::Lerp(
		FMath::Lerp(FMath::Lerp(Corner(0, 0, 0), Corner(1, 0, 0), U), FMath::Lerp(Corner(0, 1, 0), Corner(1, 1, 0), U), V),
		FMath::Lerp(FMath::Lerp(Corner(0, 0, 1), Corner(1, 0, 1), U), FMath::Lerp(Corner(0, 1, 1), Corner(1, 1, 1), U), V), W);
}

#pragma once

#include "CoreMinimal.h"
#include "TerragenGrid.generated.h"

/** Names one cell of a planet. Stays the same for the life of a baked planet, so it is safe to save. */
USTRUCT(BlueprintType)
struct TERRAGENRUNTIME_API FTerragenCellId
{
	GENERATED_BODY()

	/** Face, level, x and y packed together. -1 means "no cell". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Terragen")
	int64 Value = -1;

	FTerragenCellId() = default;
	FTerragenCellId(int32 Face, int32 Level, int32 X, int32 Y)
		: Value(int64((uint64(Face) << 61) | (uint64(Level) << 56) | (uint64(X) << 28) | uint64(Y)))
	{
	}

	bool IsValid() const { return Value != -1; }
	int32 Face() const { return int32(uint64(Value) >> 61); }
	int32 Level() const { return int32((uint64(Value) >> 56) & 31); }
	int32 X() const { return int32((uint64(Value) >> 28) & 0xFFFFFFF); }
	int32 Y() const { return int32(uint64(Value) & 0xFFFFFFF); }

	bool operator==(const FTerragenCellId& Other) const { return Value == Other.Value; }
	bool operator!=(const FTerragenCellId& Other) const { return Value != Other.Value; }
	friend uint32 GetTypeHash(const FTerragenCellId& Id) { return ::GetTypeHash(Id.Value); }
};

/**
 * The cube-sphere grid every planet is built on.
 *
 * Six cube faces with equal-angle spacing. Each face is a quadtree of tiles of 64 x 64 cells.
 * Cells are numbered face by face, row by row, at the finest (leaf) level. Vertices are the cell corners;
 * a face has one more vertex than cells along each side, so vertices on face edges exist on two or three faces.
 */
struct TERRAGENRUNTIME_API FTerragenGrid
{
	static constexpr int32 TileCells = 64;
	static constexpr int32 TileVerts = TileCells + 1;
	static constexpr int32 MaxLeafLevel = 6;

	/** Radius at sea level, in cm. */
	double Radius = 0;
	int32 LeafLevel = 0;
	/** Cells and leaf tiles along one side of a face. */
	int32 FaceCells = TileCells;
	int32 FaceTiles = 1;

	FTerragenGrid() = default;
	/** Picks the leaf level so that no cell is wider than one metre. */
	explicit FTerragenGrid(double InRadius) : FTerragenGrid(InRadius, LeafLevelFor(InRadius)) {}
	FTerragenGrid(double InRadius, int32 InLeafLevel);

	static int32 LeafLevelFor(double InRadius);

	// --- Directions. U and V run from -1 to 1 across a face.
	static FVector FaceDir(int32 Face, double U, double V);
	static void LocateDir(const FVector& Dir, int32& Face, double& U, double& V);
	static void FaceAxes(int32 Face, FVector& Normal, FVector& AxisU, FVector& AxisV);

	// --- Cells
	int32 NumCells() const { return 6 * FaceCells * FaceCells; }
	int32 CellIndex(int32 Face, int32 X, int32 Y) const { return (Face * FaceCells + Y) * FaceCells + X; }
	void SplitCell(int32 Cell, int32& Face, int32& X, int32& Y) const
	{
		// A face always has 64, 128, 256... cells to a side, so this needs no division
		const int32 Shift = 6 + LeafLevel;
		Face = Cell >> (Shift * 2);
		Y = (Cell >> Shift) & (FaceCells - 1);
		X = Cell & (FaceCells - 1);
	}
	FVector CellDir(int32 Face, int32 X, int32 Y) const;
	FVector CellDir(int32 Cell) const { int32 F, X, Y; SplitCell(Cell, F, X, Y); return CellDir(F, X, Y); }
	int32 CellAtDir(const FVector& Dir) const;
	/** Cell under a direction, plus the position inside it, 0 to 1. */
	void Locate(const FVector& Dir, int32& Face, int32& X, int32& Y, double& FracX, double& FracY) const;
	/** Area in square metres. */
	double CellArea(int32 X, int32 Y) const;
	/** Like CellIndex, but X or Y may be one step over a face edge. Returns -1 past a cube corner, where no cell exists. */
	int32 CellIndexWrapped(int32 Face, int32 X, int32 Y) const;
	/** The cells around a cell: eight, or seven at a cube corner. The four that share a side come first. */
	int32 GetNeighbours(int32 Cell, int32 (&Out)[8]) const;
	/** Every cell whose centre is within Distance (cm) of a direction. Always includes the cell under it. */
	void CellsInDisc(const FVector& Dir, double Distance, TArray<int32>& Out) const;

	FTerragenCellId ToId(int32 Cell) const { int32 F, X, Y; SplitCell(Cell, F, X, Y); return FTerragenCellId(F, LeafLevel, X, Y); }
	/** -1 if the ID does not belong to a grid of this size. */
	int32 FromId(const FTerragenCellId& Id) const;

	// --- Vertices
	int32 FaceVerts() const { return FaceCells + 1; }
	int32 NumVerts() const { return 6 * FaceVerts() * FaceVerts(); }
	int32 VertIndex(int32 Face, int32 X, int32 Y) const { return (Face * FaceVerts() + Y) * FaceVerts() + X; }
	FVector VertDir(int32 Face, int32 X, int32 Y) const;
	/** The one vertex that stands for all copies of a vertex on a face edge. */
	int32 CanonicalVert(int32 Face, int32 X, int32 Y) const;
	/** Cells touching a vertex, in ascending order: four, or three at a cube corner. */
	int32 GetVertCells(int32 Face, int32 X, int32 Y, int32 (&Out)[4]) const;
	/** Like VertIndex, but X or Y may be past a face edge. Past a cube corner the nearest edge vertex is returned. */
	int32 VertIndexWrapped(int32 Face, int32 X, int32 Y) const;

	// --- Tiles, numbered level by level from the six root tiles
	static int32 LevelStart(int32 Level) { return 2 * ((1 << (2 * Level)) - 1); }
	static int32 TileIndex(int32 Face, int32 Level, int32 X, int32 Y) { return LevelStart(Level) + (((Face << Level) + Y) << Level) + X; }
	static void SplitTile(int32 Tile, int32& Face, int32& Level, int32& X, int32& Y);
	int32 NumTiles() const { return LevelStart(LeafLevel + 1); }
	int32 NumLeafTiles() const { return 6 * FaceTiles * FaceTiles; }
	int32 LeafOfCell(int32 Face, int32 X, int32 Y) const { return (Face * FaceTiles + (Y >> 6)) * FaceTiles + (X >> 6); }
	/** Direction of a tile's centre. */
	static FVector TileDir(int32 Face, int32 Level, int32 X, int32 Y)
	{
		const double Side = double(1 << Level);
		return FaceDir(Face, (2 * X + 1) / Side - 1, (2 * Y + 1) / Side - 1);
	}

	/** Width of a tile at a level along the middle of a face, in cm. */
	double TileWidth(int32 Level) const { return Radius * UE_DOUBLE_HALF_PI / double(1 << Level); }
	/** Tangent of the angle at half-cell steps: even entries are vertices, odd entries are cell centres. */
	double Tan(int32 HalfStep) const { return (*TanTable)[HalfStep]; }

private:
	TSharedPtr<const TArray<double>, ESPMode::ThreadSafe> TanTable;
};

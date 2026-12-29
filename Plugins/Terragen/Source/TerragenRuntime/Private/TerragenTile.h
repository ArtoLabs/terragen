#pragma once

#include "Chaos/TriangleMeshImplicitObject.h"
#include "Components/PrimitiveComponent.h"
#include "LocalVertexFactory.h"
#include "RenderResource.h"
#include "Rendering/ColorVertexBuffer.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/StaticMeshVertexBuffer.h"
#include "TerragenPlanetData.h"
#include "TerragenTile.generated.h"

/** 16-bit triangle list */
class FTerragenIndexBuffer : public FIndexBuffer
{
public:
	TArray<uint16> Indices;
	int32 NumIndices = 0;

	virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
};

/**
 * Everything the graphics card needs to draw the ground or water of one tile.
 * Built on a worker thread, uploaded once, freed on the render thread when the last user lets go.
 */
class FTerragenTileMesh : public TSharedFromThis<FTerragenTileMesh, ESPMode::ThreadSafe>
{
public:
	FPositionVertexBuffer Positions;
	FStaticMeshVertexBuffer Attributes;
	FColorVertexBuffer Colors;
	/** Empty for ground, which shares one index buffer between all tiles. */
	FTerragenIndexBuffer OwnIndices;
	FLocalVertexFactory VertexFactory;
	FBox Bounds = FBox(ForceInit);
	/** Texture array slices in use, then their repeat sizes in cm. */
	float Slices[8] = {};
	float TileSizes[8] = {};

	static TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> BuildGround(const FTerragenPlanetData& Data, int32 Tile, TConstArrayView<float> SurfaceTileSizes);
	/** Null if the tile has no visible water. */
	static TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> BuildWater(const FTerragenPlanetData& Data, int32 Tile);

	/** Sends the buffers to the graphics card. Game thread. */
	void Upload();
	const FTerragenIndexBuffer& GetIndices() const;

private:
	bool bUploaded = false;

	FTerragenTileMesh();
	static TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> Make();
};

/** Physics shape of one leaf tile, relative to Origin. */
struct FTerragenTileShape
{
	Chaos::FTriangleMeshImplicitObjectPtr Mesh;
	FVector Origin = FVector::ZeroVector;

	static FTerragenTileShape Build(const FTerragenPlanetData& Data, int32 LeafTile);
};

/** Draws one tile. Every tile sits at the planet's centre and its vertices are measured from there. */
UCLASS(Transient, NotBlueprintable, NotPlaceable)
class UTerragenTileComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UTerragenTileComponent();

	TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> Mesh;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual int32 GetNumMaterials() const override { return 1; }
	virtual UMaterialInterface* GetMaterial(int32 Index) const override { return Material; }
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& Out, bool bGetDebugMaterials = false) const override;
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& Base, FMaterialInterfacePSOPrecacheParamsList& Out) override;
};

/** Solid ground of one leaf tile. */
UCLASS(Transient, NotBlueprintable, NotPlaceable)
class UTerragenCollisionComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UTerragenCollisionComponent();

	/** Call before registering. */
	void SetShape(const FTerragenTileShape& Shape);
	virtual UBodySetup* GetBodySetup() override { return Body; }
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UBodySetup> Body;
};

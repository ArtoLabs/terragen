#include "TerragenTile.h"

#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/App.h"
#include "PSOPrecache.h"
#include "PhysicsEngine/BodySetup.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"

namespace
{
	constexpr int32 Cells = FTerragenGrid::TileCells;
	constexpr int32 Verts = FTerragenGrid::TileVerts;
	constexpr int32 GridVerts = Verts * Verts;
	constexpr int32 SkirtVerts = 4 * Verts;

	/** Triangle corners of one cell, wound the way Unreal draws them. Splits the cell from (0,0) to (1,1). */
	template <typename T>
	void AddCell(TArray<T>& Out, int32 A)
	{
		const int32 B = A + 1, C = A + Verts, D = C + 1;
		Out.Append({T(A), T(D), T(B), T(A), T(C), T(D)});
	}

	TArray<uint16> MakeGroundIndices()
	{
		TArray<uint16> Out;
		Out.Reserve(Cells * Cells * 6 + 4 * Cells * 6);
		// Narrow strips keep recently used vertices in the graphics card's cache
		constexpr int32 Strip = 8;
		for (int32 X0 = 0; X0 < Cells; X0 += Strip)
		{
			for (int32 Y = 0; Y < Cells; ++Y)
			{
				for (int32 X = X0; X < X0 + Strip; ++X)
				{
					AddCell(Out, Y * Verts + X);
				}
			}
		}
		// Skirts: low y, high y, low x, high x
		for (int32 Edge = 0; Edge < 4; ++Edge)
		{
			for (int32 I = 0; I < Cells; ++I)
			{
				const int32 A = Edge < 2 ? (Edge == 0 ? 0 : GridVerts - Verts) + I : I * Verts + (Edge == 2 ? 0 : Cells);
				const int32 B = Edge < 2 ? A + 1 : A + Verts;
				const int32 LowA = GridVerts + Edge * Verts + I, LowB = LowA + 1;
				const bool bFlip = Edge == 1 || Edge == 2;
				if (bFlip)
				{
					Out.Append({uint16(A), uint16(LowA), uint16(LowB), uint16(A), uint16(LowB), uint16(B)});
				}
				else
				{
					Out.Append({uint16(A), uint16(LowB), uint16(LowA), uint16(A), uint16(B), uint16(LowB)});
				}
			}
		}
		return Out;
	}

	class FGroundIndexBuffer : public FTerragenIndexBuffer
	{
	public:
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override
		{
			Indices = MakeGroundIndices();
			FTerragenIndexBuffer::InitRHI(RHICmdList);
		}
	};
	TGlobalResource<FGroundIndexBuffer> GGroundIndices;

	uint8 ToByte(float Unit) { return uint8(FMath::Clamp(FMath::RoundToInt32(Unit * 255), 0, 255)); }
}

void FTerragenIndexBuffer::InitRHI(FRHICommandListBase& RHICmdList)
{
	NumIndices = Indices.Num();
	const FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::CreateIndex<uint16>(TEXT("TerragenIndices"), NumIndices)
		.AddUsage(BUF_Static)
		.SetInitActionInitializer()
		.DetermineInitialState();
	TRHIBufferInitializer<uint16> Initializer = RHICmdList.CreateBufferInitializer(Desc);
	Initializer.WriteArray(MakeConstArrayView(Indices));
	IndexBufferRHI = Initializer.Finalize();
	Indices.Empty();
}

FTerragenTileMesh::FTerragenTileMesh()
	: VertexFactory(GMaxRHIFeatureLevel, "TerragenTile")
{
}

TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> FTerragenTileMesh::Make()
{
	return MakeShareable(new FTerragenTileMesh(), [](FTerragenTileMesh* Mesh)
	{
		if (!Mesh->bUploaded)
		{
			delete Mesh;
			return;
		}
		ENQUEUE_RENDER_COMMAND(TerragenFreeTile)([Mesh](FRHICommandListImmediate&)
		{
			Mesh->VertexFactory.ReleaseResource();
			Mesh->Positions.ReleaseResource();
			Mesh->Attributes.ReleaseResource();
			Mesh->Colors.ReleaseResource();
			Mesh->OwnIndices.ReleaseResource();
			delete Mesh;
		});
	});
}

void FTerragenTileMesh::Upload()
{
	if (bUploaded || !FApp::CanEverRender())
	{
		return;
	}
	bUploaded = true;
	ENQUEUE_RENDER_COMMAND(TerragenUploadTile)([Mesh = AsShared()](FRHICommandListImmediate& RHICmdList)
	{
		Mesh->Positions.InitResource(RHICmdList);
		Mesh->Attributes.InitResource(RHICmdList);
		Mesh->Colors.InitResource(RHICmdList);
		if (Mesh->OwnIndices.Indices.Num() > 0)
		{
			Mesh->OwnIndices.InitResource(RHICmdList);
		}
		FLocalVertexFactory::FDataType Streams;
		Mesh->Positions.BindPositionVertexBuffer(&Mesh->VertexFactory, Streams);
		Mesh->Attributes.BindTangentVertexBuffer(&Mesh->VertexFactory, Streams);
		Mesh->Attributes.BindPackedTexCoordVertexBuffer(&Mesh->VertexFactory, Streams);
		Mesh->Attributes.BindLightMapVertexBuffer(&Mesh->VertexFactory, Streams, 0);
		Mesh->Colors.BindColorVertexBuffer(&Mesh->VertexFactory, Streams);
		Mesh->VertexFactory.SetData(RHICmdList, Streams);
		Mesh->VertexFactory.InitResource(RHICmdList);
	});
}

const FTerragenIndexBuffer& FTerragenTileMesh::GetIndices() const
{
	return OwnIndices.NumIndices > 0 ? OwnIndices : GGroundIndices;
}

TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> FTerragenTileMesh::BuildGround(const FTerragenPlanetData& Data, int32 Tile, TConstArrayView<float> SurfaceTileSizes)
{
	const FTerragenGrid& Grid = Data.Grid;
	int32 Face, Level, TX, TY;
	FTerragenGrid::SplitTile(Tile, Face, Level, TX, TY);
	const int32 Step = 1 << (Grid.LeafLevel - Level);

	TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> Mesh = Make();
	TArray<FVector3f> Points;
	Points.SetNumUninitialized(GridVerts + SkirtVerts);
	Mesh->Attributes.Init(GridVerts + SkirtVerts, 3, false);
	Mesh->Colors.Init(GridVerts + SkirtVerts, false);

	const FTerragenTileSurfaces& Surfaces = Data.Surfaces[Tile];
	TArray<uint8> Weights;
	Surfaces.Unpack(Weights);
	for (int32 S = 0; S < Surfaces.Count; ++S)
	{
		Mesh->Slices[S] = Surfaces.Ids[S];
		Mesh->TileSizes[S] = SurfaceTileSizes.IsValidIndex(Surfaces.Ids[S]) ? SurfaceTileSizes[Surfaces.Ids[S]] : 250.f;
	}

	const double CellWidth = Grid.TileWidth(Level) / Cells;
	const double SkirtDepth = CellWidth * 1.5 + 20;
	const int32 Reach = Step * 4;

	const auto SetVert = [&](int32 V, int32 X, int32 Y, bool bSkirt)
	{
		const int32 GX = (TX * Cells + X) * Step, GY = (TY * Cells + Y) * Step;
		const int32 Source = Grid.VertIndex(Face, GX, GY);
		const FVector Dir = Grid.VertDir(Face, GX, GY);
		const float Altitude = Data.VertAltitude(Source);
		const FVector Point = Dir * (Grid.Radius + Altitude - (bSkirt ? SkirtDepth : 0));
		Points[V] = FVector3f(Point);
		Mesh->Bounds += Point;

		const FVector Normal = Data.VertNormal(Face, GX, GY, Step);
		FVector AxisN, AxisU, AxisV;
		FTerragenGrid::FaceAxes(Face, AxisN, AxisU, AxisV);
		const FVector Tangent = (AxisU - Normal * (AxisU | Normal)).GetSafeNormal();
		Mesh->Attributes.SetVertexTangents(V, FVector3f(Tangent), FVector3f(Normal ^ Tangent), FVector3f(Normal));

		// Height above water in metres, for damp ground, and how sheltered the spot is, for soft shading in valleys
		const float AboveWater = Data.Water[Source] == FTerragenPlanetData::NoWater ? 10.f : FMath::Clamp((Altitude - Data.DecodeHeight(Data.Water[Source])) / 100, -10.f, 10.f);
		const float Around = (Data.VertAltitude(Grid.VertIndexWrapped(Face, GX + Reach, GY)) + Data.VertAltitude(Grid.VertIndexWrapped(Face, GX - Reach, GY))
			+ Data.VertAltitude(Grid.VertIndexWrapped(Face, GX, GY + Reach)) + Data.VertAltitude(Grid.VertIndexWrapped(Face, GX, GY - Reach))) / 4;
		const float Sheltered = FMath::Clamp(float((Around - Altitude) / (CellWidth * 4)) * 2, -1.f, 1.f);
		Mesh->Attributes.SetVertexUV(V, 0, FVector2f(AboveWater, Sheltered));

		uint8 W[8] = {};
		for (int32 S = 0; S < Surfaces.Count; ++S)
		{
			W[S] = Weights[S * GridVerts + Y * Verts + X];
		}
		Mesh->Colors.VertexColor(V) = FColor(W[0], W[1], W[2], W[3]);
		Mesh->Attributes.SetVertexUV(V, 1, FVector2f(W[4] / 255.f, W[5] / 255.f));
		Mesh->Attributes.SetVertexUV(V, 2, FVector2f(W[6] / 255.f, W[7] / 255.f));
	};

	for (int32 Y = 0; Y < Verts; ++Y)
	{
		for (int32 X = 0; X < Verts; ++X)
		{
			SetVert(Y * Verts + X, X, Y, false);
		}
	}
	for (int32 I = 0; I < Verts; ++I)
	{
		SetVert(GridVerts + I, I, 0, true);
		SetVert(GridVerts + Verts + I, I, Cells, true);
		SetVert(GridVerts + 2 * Verts + I, 0, I, true);
		SetVert(GridVerts + 3 * Verts + I, Cells, I, true);
	}
	Mesh->Positions.Init(Points, false);
	return Mesh;
}

TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> FTerragenTileMesh::BuildWater(const FTerragenPlanetData& Data, int32 Tile)
{
	const FTerragenGrid& Grid = Data.Grid;
	int32 Face, Level, TX, TY;
	FTerragenGrid::SplitTile(Tile, Face, Level, TX, TY);
	const int32 Step = 1 << (Grid.LeafLevel - Level);

	const auto Source = [&](int32 X, int32 Y) { return Grid.VertIndex(Face, (TX * Cells + X) * Step, (TY * Cells + Y) * Step); };
	TArray<int32> Remap;
	Remap.Init(INDEX_NONE, GridVerts);
	TArray<int32> Used;
	TArray<uint16> Indices;
	for (int32 Y = 0; Y < Cells; ++Y)
	{
		for (int32 X = 0; X < Cells; ++X)
		{
			bool bAll = true, bAny = false;
			for (int32 K = 0; K < 4; ++K)
			{
				const int32 V = Source(X + (K & 1), Y + (K >> 1));
				bAll &= Data.Water[V] != FTerragenPlanetData::NoWater;
				bAny |= Data.Water[V] != FTerragenPlanetData::NoWater && Data.Water[V] >= Data.Heights[V];
			}
			if (!bAll || !bAny)
			{
				continue;
			}
			const int32 Corner = Y * Verts + X;
			for (const int32 V : {Corner, Corner + Verts + 1, Corner + 1, Corner, Corner + Verts, Corner + Verts + 1})
			{
				if (Remap[V] == INDEX_NONE)
				{
					Remap[V] = Used.Add(V);
				}
				Indices.Add(uint16(Remap[V]));
			}
		}
	}
	if (Used.IsEmpty())
	{
		return nullptr;
	}

	TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> Mesh = Make();
	TArray<FVector3f> Points;
	Points.SetNumUninitialized(Used.Num());
	Mesh->Attributes.Init(Used.Num(), 1, false);
	Mesh->Colors.Init(Used.Num(), false);
	FVector AxisN, AxisU, AxisV;
	FTerragenGrid::FaceAxes(Face, AxisN, AxisU, AxisV);
	for (int32 I = 0; I < Used.Num(); ++I)
	{
		const int32 X = (TX * Cells + Used[I] % Verts) * Step, Y = (TY * Cells + Used[I] / Verts) * Step;
		const int32 V = Grid.VertIndex(Face, X, Y);
		const FVector Dir = Grid.VertDir(Face, X, Y);
		const FVector Point = Dir * (Grid.Radius + Data.DecodeHeight(Data.Water[V]));
		Points[I] = FVector3f(Point);
		Mesh->Bounds += Point;

		// The tangent carries the direction of flow, red carries whether there is any
		const uint8 Flow = Data.CellFlow[Grid.CellIndex(Face, FMath::Min(X, Grid.FaceCells - 1), FMath::Min(Y, Grid.FaceCells - 1))];
		const float Turn = (Flow - 1) / 255.f * UE_TWO_PI;
		const FVector Along = Flow ? AxisU * FMath::Cos(Turn) + AxisV * FMath::Sin(Turn) : AxisU;
		const FVector Tangent = (Along - Dir * (Along | Dir)).GetSafeNormal();
		Mesh->Attributes.SetVertexTangents(I, FVector3f(Tangent), FVector3f(Dir ^ Tangent), FVector3f(Dir));
		const float Depth = (Data.DecodeHeight(Data.Water[V]) - Data.VertAltitude(V)) / 100;
		Mesh->Attributes.SetVertexUV(I, 0, FVector2f(Depth, 0));
		Mesh->Colors.VertexColor(I) = FColor(Flow ? 255 : 0, ToByte(Depth / 4), 0, 255);
	}
	Mesh->Positions.Init(Points, false);
	Mesh->OwnIndices.Indices = MoveTemp(Indices);
	Mesh->OwnIndices.NumIndices = Mesh->OwnIndices.Indices.Num();
	return Mesh;
}

FTerragenTileShape FTerragenTileShape::Build(const FTerragenPlanetData& Data, int32 LeafTile)
{
	const FTerragenGrid& Grid = Data.Grid;
	const int32 Face = LeafTile / (Grid.FaceTiles * Grid.FaceTiles);
	const int32 Rest = LeafTile - Face * Grid.FaceTiles * Grid.FaceTiles;
	const int32 X0 = Rest % Grid.FaceTiles * Cells, Y0 = Rest / Grid.FaceTiles * Cells;

	FTerragenTileShape Out;
	Out.Origin = Data.VertPosition(Face, X0 + Cells / 2, Y0 + Cells / 2);

	Chaos::FTriangleMeshImplicitObject::ParticlesType Points;
	Points.AddParticles(GridVerts);
	for (int32 Y = 0; Y < Verts; ++Y)
	{
		for (int32 X = 0; X < Verts; ++X)
		{
			Points.SetX(Y * Verts + X, FVector3f(Data.VertPosition(Face, X0 + X, Y0 + Y) - Out.Origin));
		}
	}
	TArray<int32> Corners;
	Corners.Reserve(Cells * Cells * 6);
	for (int32 Y = 0; Y < Cells; ++Y)
	{
		for (int32 X = 0; X < Cells; ++X)
		{
			AddCell(Corners, Y * Verts + X);
		}
	}
	// The physics engine winds triangles the other way round from the renderer
	TArray<Chaos::TVec3<uint16>> Triangles;
	Triangles.Reserve(Corners.Num() / 3);
	for (int32 I = 0; I < Corners.Num(); I += 3)
	{
		Triangles.Add(Chaos::TVec3<uint16>(uint16(Corners[I + 1]), uint16(Corners[I]), uint16(Corners[I + 2])));
	}
	Out.Mesh = new Chaos::FTriangleMeshImplicitObject(MoveTemp(Points), MoveTemp(Triangles), TArray<uint16>());
	return Out;
}

// ---------------------------------------------------------------- Drawing

namespace
{
	class FTerragenTileProxy final : public FPrimitiveSceneProxy
	{
	public:
		FTerragenTileProxy(const UTerragenTileComponent& Component)
			: FPrimitiveSceneProxy(&Component), Mesh(Component.Mesh)
			, Material(Component.GetMaterial(0) ? Component.GetMaterial(0) : UMaterial::GetDefaultMaterial(MD_Surface))
			, Relevance(Material->GetRelevance_Concurrent(GetScene().GetShaderPlatform()))
		{
			bVerifyUsedMaterials = false;
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t Unique;
			return reinterpret_cast<size_t>(&Unique);
		}

		virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override
		{
			FMeshBatch Batch;
			FillBatch(Batch, Material->GetRenderProxy());
			PDI->DrawMesh(Batch, FLT_MAX);
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& Family, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			const bool bWireframe = AllowDebugViewmodes() && Family.EngineShowFlags.Wireframe;
			const FMaterialRenderProxy* Proxy = Material->GetRenderProxy();
			if (bWireframe && GEngine->WireframeMaterial)
			{
				FColoredMaterialRenderProxy* Lines = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), FLinearColor(0.2f, 0.6f, 0.3f));
				Collector.RegisterOneFrameMaterialProxy(Lines);
				Proxy = Lines;
			}
			for (int32 View = 0; View < Views.Num(); ++View)
			{
				if (VisibilityMap & (1 << View))
				{
					FMeshBatch& Batch = Collector.AllocateMesh();
					FillBatch(Batch, Proxy);
					Batch.bWireframe = bWireframe;
					Batch.bCanApplyViewModeOverrides = !bWireframe;
					Collector.AddMesh(View, Batch);
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Out;
			Out.bDrawRelevance = IsShown(View);
			Out.bShadowRelevance = IsShadowCast(View);
			// Debug views need the slower path; everything else uses draw commands made once
			const bool bDebugView = IsRichView(*View->Family) || View->Family->EngineShowFlags.Wireframe || IsSelected();
			Out.bStaticRelevance = !bDebugView;
			Out.bDynamicRelevance = bDebugView;
			Out.bRenderInMainPass = ShouldRenderInMainPass();
			Out.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
			Out.bRenderCustomDepth = ShouldRenderCustomDepth();
			Relevance.SetPrimitiveViewRelevance(Out);
			return Out;
		}

		virtual bool CanBeOccluded() const override { return !Relevance.bDisableDepthTest; }
		virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }

	private:
		TSharedPtr<FTerragenTileMesh, ESPMode::ThreadSafe> Mesh;
		UMaterialInterface* Material;
		FMaterialRelevance Relevance;

		void FillBatch(FMeshBatch& Batch, const FMaterialRenderProxy* Proxy) const
		{
			const FTerragenIndexBuffer& Indices = Mesh->GetIndices();
			FMeshBatchElement& Element = Batch.Elements[0];
			Element.IndexBuffer = &Indices;
			Element.PrimitiveUniformBuffer = GetUniformBuffer();
			Element.FirstIndex = 0;
			Element.NumPrimitives = Indices.NumIndices / 3;
			Element.MinVertexIndex = 0;
			Element.MaxVertexIndex = Mesh->Positions.GetNumVertices() - 1;
			Batch.VertexFactory = &Mesh->VertexFactory;
			Batch.MaterialRenderProxy = Proxy;
			Batch.Type = PT_TriangleList;
			Batch.DepthPriorityGroup = SDPG_World;
			Batch.ReverseCulling = IsLocalToWorldDeterminantNegative();
			Batch.LODIndex = 0;
			Batch.SegmentIndex = 0;
			Batch.CastShadow = true;
			Batch.bUseForDepthPass = true;
			Batch.bUseAsOccluder = true;
			Batch.bUseForMaterial = true;
		}
	};
}

UTerragenTileComponent::UTerragenTileComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	Mobility = EComponentMobility::Static;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	bReceivesDecals = true;
	CastShadow = true;
	bUseAsOccluder = true;
	bSelectable = true;
}

FPrimitiveSceneProxy* UTerragenTileComponent::CreateSceneProxy()
{
	return Mesh && FApp::CanEverRender() ? new FTerragenTileProxy(*this) : nullptr;
}

FBoxSphereBounds UTerragenTileComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return Mesh ? FBoxSphereBounds(Mesh->Bounds).TransformBy(LocalToWorld) : FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0);
}

void UTerragenTileComponent::GetUsedMaterials(TArray<UMaterialInterface*>& Out, bool) const
{
	if (Material)
	{
		Out.Add(Material);
	}
}

void UTerragenTileComponent::CollectPSOPrecacheData(const FPSOPrecacheParams& Base, FMaterialInterfacePSOPrecacheParamsList& Out)
{
	FMaterialInterfacePSOPrecacheParams& Params = Out[Out.AddDefaulted()];
	Params.MaterialInterface = Material ? Material.Get() : UMaterial::GetDefaultMaterial(MD_Surface);
	Params.PSOPrecacheParams = Base;
	Params.VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));
}

// ---------------------------------------------------------------- Collision

UTerragenCollisionComponent::UTerragenCollisionComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	Mobility = EComponentMobility::Static;
	SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	CanCharacterStepUpOn = ECB_Yes;
	bHiddenInGame = true;
}

void UTerragenCollisionComponent::SetShape(const FTerragenTileShape& Shape)
{
	Body = NewObject<UBodySetup>(this, NAME_None, RF_Transient);
	Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
	Body->bDoubleSidedGeometry = true;
	Body->bNeverNeedsCookedCollisionData = true;
	Body->TriMeshGeometries.Add(Shape.Mesh);
	Body->bCreatedPhysicsMeshes = true;
	SetRelativeLocation_Direct(Shape.Origin);
}

FBoxSphereBounds UTerragenCollisionComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (Body && Body->TriMeshGeometries.Num() > 0)
	{
		const Chaos::FAABB3 Box = Body->TriMeshGeometries[0]->BoundingBox();
		return FBoxSphereBounds(FBox(Box.Min(), Box.Max())).TransformBy(LocalToWorld);
	}
	return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0);
}

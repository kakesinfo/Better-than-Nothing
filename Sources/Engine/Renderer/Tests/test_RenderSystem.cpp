#include <Common/JobSystem.hpp>
#include <Common/RenderSettings.hpp>
#include <Data/Graphics/VertexData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <Renderer/System/RenderSystem.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	// ResourceManager without a rendering device: fine for collection tests that
	// never register GPU resources (mesh/pipeline lookups return nullptr).
	class RenderSystemTest : public ::testing::Test
	{
	protected:
		ResourceManager m_resourceManager{nullptr};
		RenderSystem	m_renderSystem{&m_resourceManager};
		Scene			m_scene{nullptr};

		SceneObject AddMeshEntity(const ResourceId meshId)
		{
			SceneObject obj = m_scene.CreateObject("mesh");
			auto&		meshComp = obj.AddComponent<MeshComponent>();
			meshComp.meshId = meshId;
			return obj;
		}
	};
}

TEST_F(RenderSystemTest, ShouldIncludeInAccelerationStructureExcludesGrass)
{
	EXPECT_TRUE(RenderSystem::ShouldIncludeInAccelerationStructure(false));
	EXPECT_FALSE(RenderSystem::ShouldIncludeInAccelerationStructure(true));
}

TEST_F(RenderSystemTest, CollectTlasInstancesEmptyScene)
{
	m_renderSystem.CollectTlasInstances(m_scene);
	EXPECT_TRUE(m_renderSystem.GetTlasInstances().empty());
}

TEST_F(RenderSystemTest, CollectTlasInstancesSkipsInvalidMeshIds)
{
	AddMeshEntity(InvalidResourceId);
	m_renderSystem.CollectTlasInstances(m_scene);
	EXPECT_TRUE(m_renderSystem.GetTlasInstances().empty());
}

TEST_F(RenderSystemTest, CollectTlasInstancesExcludesGrassAndWaterChunks)
{
	SceneObject grass = AddMeshEntity(42u);
	grass.AddComponent<GrassChunkComponent>();
	SceneObject water = AddMeshEntity(43u);
	water.AddComponent<WaterChunkComponent>();

	m_renderSystem.CollectTlasInstances(m_scene);
	EXPECT_TRUE(m_renderSystem.GetTlasInstances().empty());
}

TEST_F(RenderSystemTest, CollectTlasInstancesExcludesTessellatedTerrainChunks)
{
	auto& settings = RenderSettings::Get();
	const bool prevSupported = settings.tessellationSupported;
	const bool prevEnabled = settings.enableTessellation;
	settings.tessellationSupported = true;
	settings.enableTessellation = true;

	// If the terrain chunk were not skipped before GetMeshData(), this test would
	// throw because ResourceManager has no mesh registered for id 44.
	SceneObject terrain = AddMeshEntity(44u);
	terrain.AddComponent<TerrainChunkComponent>();

	EXPECT_NO_THROW(m_renderSystem.CollectTlasInstances(m_scene));
	EXPECT_TRUE(m_renderSystem.GetTlasInstances().empty());

	settings.tessellationSupported = prevSupported;
	settings.enableTessellation = prevEnabled;
}

TEST_F(RenderSystemTest, BuildDrawStreamsEmptySceneProducesNoPackets)
{
	RenderViewContext context{};
	context.mainViewProj = Matrix4::Identity;
	m_renderSystem.BuildDrawStreams(m_scene, context);

	EXPECT_EQ(m_renderSystem.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(m_renderSystem.GetTransparentStream()->Size(), 0u);
	EXPECT_EQ(m_renderSystem.GetWaterStream()->Size(), 0u);
	EXPECT_EQ(m_renderSystem.GetWaterReflectionStream()->Size(), 0u);
	EXPECT_EQ(m_renderSystem.GetWaterRefractionStream()->Size(), 0u);
	EXPECT_EQ(m_renderSystem.GetWaterFoamStream()->Size(), 0u);
}

TEST_F(RenderSystemTest, BuildDrawStreamsSkipsInvalidMeshIds)
{
	// Invalid mesh ids are skipped before any resource lookup (GetMeshData
	// throws for unknown ids, so this also pins the skip order).
	AddMeshEntity(InvalidResourceId);

	RenderViewContext context{};
	context.mainViewProj = Matrix4::Identity;
	m_renderSystem.BuildDrawStreams(m_scene, context);

	EXPECT_EQ(m_renderSystem.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(m_renderSystem.GetTransparentStream()->Size(), 0u);
}

TEST(RenderSystemTessellationTest, ComputeTessellationFactorFallsOffMonotonically)
{
	constexpr float minD = 16.0f;
	constexpr float maxD = 320.0f;
	constexpr float maxF = 8.0f;

	EXPECT_FLOAT_EQ(RenderSystem::ComputeTessellationFactor(0.0f, minD, maxD, maxF), maxF);
	EXPECT_FLOAT_EQ(RenderSystem::ComputeTessellationFactor(minD, minD, maxD, maxF), maxF);
	EXPECT_FLOAT_EQ(RenderSystem::ComputeTessellationFactor(maxD, minD, maxD, maxF), 1.0f);
	EXPECT_FLOAT_EQ(RenderSystem::ComputeTessellationFactor(1000.0f, minD, maxD, maxF), 1.0f);

	const float nearF = RenderSystem::ComputeTessellationFactor(60.0f, minD, maxD, maxF);
	const float midF = RenderSystem::ComputeTessellationFactor(160.0f, minD, maxD, maxF);
	const float farF = RenderSystem::ComputeTessellationFactor(260.0f, minD, maxD, maxF);
	EXPECT_GT(nearF, midF);
	EXPECT_GT(midF, farF);
	EXPECT_GT(farF, 1.0f);

	EXPECT_FLOAT_EQ(RenderSystem::ComputeTessellationFactor(0.0f, minD, maxD, 1.0f), 1.0f);
}

TEST(RenderSystemTessellationTest, EstimateTessellatedTrianglesScalesQuadratically)
{
	EXPECT_EQ(RenderSystem::EstimateTessellatedTriangles(128u, 1.0f), 128u);
	EXPECT_EQ(RenderSystem::EstimateTessellatedTriangles(128u, 2.0f), 512u);
	EXPECT_EQ(RenderSystem::EstimateTessellatedTriangles(128u, 4.0f), 2048u);
	EXPECT_EQ(RenderSystem::EstimateTessellatedTriangles(0u, 8.0f), 0u);
}

TEST(RenderSystemParallelTest, BuildDrawStreamsParallelMatchesSequentialDeterministically)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 24u;
	mesh.vertexOffset = 1234;
	mesh.vertexByteOffset = static_cast<uint64_t>(1234u) * sizeof(VertexData);
	mesh.indexCount = 36u;
	mesh.firstIndex = 5678u;
	mesh.indexByteOffset = static_cast<uint64_t>(5678u) * 4u;
	mesh.usesUberBuffer = true;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache opaqueMat{};
	opaqueMat.pipelineName = "GBuffer::Opaque";
	opaqueMat.alphaMode = EAlphaMode::Opaque;
	opaqueMat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const ResourceId opaqueMatId = rm.RegisterMaterialCacheForTest(opaqueMat);

	MaterialResourceCache transMat{};
	transMat.pipelineName = "Forward::PBR";
	transMat.alphaMode = EAlphaMode::Blend;
	transMat.descriptorSetHandle = Handle(11u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const ResourceId transMatId = rm.RegisterMaterialCacheForTest(transMat);

	PipelineResourceCache opaquePipe{};
	opaquePipe.name = "GBuffer::Opaque";
	opaquePipe.layoutName = "GBuffer::Standard";
	opaquePipe.pipeline = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	opaquePipe.pipelineLayout = Handle(1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(opaquePipe);

	PipelineResourceCache pbrPipe{};
	pbrPipe.name = "Forward::PBR";
	pbrPipe.layoutName = "Forward::PBR";
	pbrPipe.pipeline = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	pbrPipe.pipelineLayout = Handle(2u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(pbrPipe);

	PipelineResourceCache grassPipe{};
	grassPipe.name = "GBuffer::Grass";
	grassPipe.layoutName = "GBuffer::Grass";
	grassPipe.pipeline = Handle(3u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	grassPipe.pipelineLayout = Handle(3u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(grassPipe);

	PipelineResourceCache waterPipe{};
	waterPipe.name = "Water::Surface";
	waterPipe.layoutName = "Water::Surface";
	waterPipe.pipeline = Handle(4u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	waterPipe.pipelineLayout = Handle(4u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(waterPipe);

	RenderFrameSnapshot snapshot{};
	constexpr uint32_t	kRenderables = 2048u;
	snapshot.renderables.reserve(kRenderables);
	for (uint32_t i = 0; i < kRenderables; ++i)
	{
		RenderableSnapshot item{};
		item.meshId = meshId;
		const float z = (i % 4u == 0u) ? 20.0f : -10.0f - static_cast<float>(i % 30u);
		const float x = static_cast<float>(static_cast<int>(i % 15u) - 7);
		item.worldMatrix = Matrix4::Identity.Translate(x, 0.0f, z);
		item.prevWorldMatrix = item.worldMatrix;
		if (i % 16u == 0u)
			item.flags = RenderableFlags::WaterChunk;
		else if (i % 8u == 0u)
			item.flags = RenderableFlags::GrassChunk;
		else if (i % 5u == 0u)
			item.materialId = transMatId;
		else
			item.materialId = opaqueMatId;
		snapshot.renderables.push_back(item);
	}

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Perspective(90.0f, 1.0f, 0.1f, 100.0f);
	ctx.reflectionViewProj = ctx.mainViewProj;
	ctx.reflectionEnabled = true;
	ctx.refractionEnabled = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGlobalDescriptorSet = Handle(101u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGlobalDescriptorSet = Handle(102u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.globalDynamicOffsets[0] = 256u;
	ctx.globalDynamicOffsets[1] = 192u;
	ctx.globalDynamicOffsetCount = 2u;
	ctx.pointLightDescriptorSet = Handle(103u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.waterDescriptorSet = Handle(104u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.forwardIblDescriptorSet = Handle(105u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevGrass = settings.enableProceduralGrass;
	const bool prevTess = settings.enableTessellation;
	settings.enableGPUCulling = true;
	settings.enableProceduralGrass = true;
	settings.enableTessellation = false;

	JobSystem	 js(4);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &js);

	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), seqSys.GetOpaqueStream()->Size());
	EXPECT_EQ(parSys.GetTransparentStream()->Size(), seqSys.GetTransparentStream()->Size());
	EXPECT_EQ(parSys.GetTransparentBeforeWaterStream()->Size(), seqSys.GetTransparentBeforeWaterStream()->Size());
	EXPECT_EQ(parSys.GetWaterStream()->Size(), seqSys.GetWaterStream()->Size());
	EXPECT_EQ(parSys.GetWaterReflectionStream()->Size(), seqSys.GetWaterReflectionStream()->Size());
	EXPECT_EQ(parSys.GetWaterRefractionStream()->Size(), seqSys.GetWaterRefractionStream()->Size());
	EXPECT_EQ(parSys.GetGpuObjects().size(), seqSys.GetGpuObjects().size());
	EXPECT_EQ(parSys.GetCpuFrustumCulledOpaque(), seqSys.GetCpuFrustumCulledOpaque());

	for (size_t i = 0; i < seqSys.GetGpuObjects().size(); ++i)
	{
		EXPECT_EQ(parSys.GetGpuObjects()[i].objectId, seqSys.GetGpuObjects()[i].objectId);
		EXPECT_EQ(parSys.GetGpuObjects()[i].firstIndex, 5678u);
		EXPECT_EQ(parSys.GetGpuObjects()[i].vertexOffset, 1234);
		EXPECT_EQ(seqSys.GetGpuObjects()[i].firstIndex, 5678u);
		EXPECT_EQ(seqSys.GetGpuObjects()[i].vertexOffset, 1234);
	}

	// Verify parallel vs sequential Build() produces identical DrawPacket order
	const auto seqOpaque = seqSys.GetOpaqueStream()->Build();
	const auto parOpaque = parSys.GetOpaqueStream()->Build();
	auto	   sIt = seqOpaque.begin();
	auto	   pIt = parOpaque.begin();
	for (; sIt != seqOpaque.end() && pIt != parOpaque.end(); ++sIt, ++pIt)
	{
		EXPECT_EQ(pIt->pipeline, sIt->pipeline);
		EXPECT_EQ(pIt->pipelineLayout, sIt->pipelineLayout);
		EXPECT_EQ(pIt->descriptorSetCount, sIt->descriptorSetCount);
		EXPECT_EQ(pIt->descriptorSets[0], ctx.globalDescriptorSet);
		EXPECT_EQ(sIt->descriptorSets[0], ctx.globalDescriptorSet);
		EXPECT_EQ(pIt->indirectCommandIndex, sIt->indirectCommandIndex);
		EXPECT_EQ(pIt->firstIndex, 5678u);
		EXPECT_EQ(pIt->vertexOffset, 1234);
		EXPECT_EQ(sIt->firstIndex, 5678u);
		EXPECT_EQ(sIt->vertexOffset, 1234);
		EXPECT_EQ(pIt->dynamicOffsetCount, 2u);
		EXPECT_EQ(pIt->dynamicOffsets[0], 256u);
		EXPECT_EQ(pIt->dynamicOffsets[1], 192u);
		EXPECT_EQ(sIt->dynamicOffsetCount, 2u);
		EXPECT_EQ(sIt->dynamicOffsets[0], 256u);
		EXPECT_EQ(sIt->dynamicOffsets[1], 192u);
	}
	EXPECT_EQ(sIt, seqOpaque.end());
	EXPECT_EQ(pIt, parOpaque.end());

	auto verifyViewStream = [](DrawStream* seqStream, DrawStream* parStream, const Handle expectedSet0) {
		const auto seqView = seqStream->Build();
		const auto parView = parStream->Build();
		auto	   sv = seqView.begin();
		auto	   pv = parView.begin();
		for (; sv != seqView.end() && pv != parView.end(); ++sv, ++pv)
		{
			EXPECT_EQ(sv->descriptorSets[0], expectedSet0);
			EXPECT_EQ(pv->descriptorSets[0], expectedSet0);
			EXPECT_EQ(sv->firstIndex, 5678u);
			EXPECT_EQ(sv->vertexOffset, 1234);
			EXPECT_EQ(pv->firstIndex, 5678u);
			EXPECT_EQ(pv->vertexOffset, 1234);
			EXPECT_EQ(sv->dynamicOffsetCount, 2u);
			EXPECT_EQ(sv->dynamicOffsets[0], 256u);
			EXPECT_EQ(sv->dynamicOffsets[1], 192u);
			EXPECT_EQ(pv->dynamicOffsetCount, 2u);
			EXPECT_EQ(pv->dynamicOffsets[0], 256u);
			EXPECT_EQ(pv->dynamicOffsets[1], 192u);
		}
		EXPECT_EQ(sv, seqView.end());
		EXPECT_EQ(pv, parView.end());
	};
	verifyViewStream(seqSys.GetWaterReflectionStream(), parSys.GetWaterReflectionStream(), ctx.reflectionGlobalDescriptorSet);
	verifyViewStream(seqSys.GetWaterRefractionStream(), parSys.GetWaterRefractionStream(), ctx.refractionGlobalDescriptorSet);

	settings.enableGPUCulling = prevGpuCull;
	settings.enableProceduralGrass = prevGrass;
	settings.enableTessellation = prevTess;
}

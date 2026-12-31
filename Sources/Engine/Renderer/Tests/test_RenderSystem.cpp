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

TEST(RenderSystemParallelTest, MdiBucketingMatchesBetweenSequentialAndParallel)
{
	ResourceManager rm(nullptr);

	MeshResourceCache meshA{};
	meshA.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	meshA.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	meshA.vertexCount = 24u;
	meshA.indexCount = 36u;
	meshA.firstIndex = 0u;
	meshA.vertexOffset = 0;
	meshA.boundsMin = Vector3(-0.5f);
	meshA.boundsMax = Vector3(0.5f);
	const ResourceId meshAId = rm.RegisterMeshCacheForTest(meshA);

	MeshResourceCache meshB = meshA;
	meshB.vertexBuffer = Handle(3u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	meshB.indexBuffer = Handle(4u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	meshB.firstIndex = 128u;
	meshB.vertexOffset = 64;
	const ResourceId meshBId = rm.RegisterMeshCacheForTest(meshB);

	MaterialResourceCache opaqueMat{};
	opaqueMat.pipelineName = "GBuffer::Opaque";
	opaqueMat.alphaMode = EAlphaMode::Opaque;
	opaqueMat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	opaqueMat.bindlessIndex = 7u;
	const ResourceId opaqueMatId = rm.RegisterMaterialCacheForTest(opaqueMat);

	MaterialResourceCache maskedMat{};
	maskedMat.pipelineName = "GBuffer::Masked";
	maskedMat.alphaMode = EAlphaMode::Mask;
	maskedMat.descriptorSetHandle = Handle(11u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	maskedMat.bindlessIndex = 12u;
	const ResourceId maskedMatId = rm.RegisterMaterialCacheForTest(maskedMat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "GBuffer::MDI";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::Masked", 2u);
	regPipe("GBuffer::OpaqueMDI", 10u);
	regPipe("GBuffer::MaskedMDI", 11u);

	RenderFrameSnapshot snapshot{};
	constexpr size_t	kCount = 1500u; // Exceeds kParallelThreshold (1024)
	snapshot.renderables.reserve(kCount);
	for (size_t i = 0; i < kCount; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = static_cast<uint32_t>(i + 1u);
		item.meshId = (i % 3u == 0u) ? meshBId : meshAId;
		item.materialId = (i % 5u == 0u) ? maskedMatId : opaqueMatId;
		item.worldMatrix = Matrix4::Identity;
		item.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.globalDynamicOffsets = {256u, 192u, 0u, 0u};
	ctx.globalDynamicOffsetCount = 2u;

	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	// All opaque/masked items should be routed into 4 MDI buckets (2 pipelines x 2 uber chunks).
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(seqSys.GetMdiBucketCount(), 4u);
	EXPECT_EQ(parSys.GetMdiBucketCount(), 4u);
	ASSERT_EQ(seqSys.GetGpuObjects().size(), kCount);
	ASSERT_EQ(parSys.GetGpuObjects().size(), kCount);
	ASSERT_EQ(seqSys.GetMdiObjects().size(), kCount);
	ASSERT_EQ(parSys.GetMdiObjects().size(), kCount);

	const auto& seqBuckets = seqSys.GetOpaqueStream()->GetMdiBuckets();
	const auto& parBuckets = parSys.GetOpaqueStream()->GetMdiBuckets();
	ASSERT_EQ(seqBuckets.size(), parBuckets.size());
	for (size_t b = 0; b < seqBuckets.size(); ++b)
	{
		EXPECT_EQ(parBuckets[b].pipeline, seqBuckets[b].pipeline);
		EXPECT_EQ(parBuckets[b].vertexBuffer, seqBuckets[b].vertexBuffer);
		EXPECT_EQ(parBuckets[b].indexBuffer, seqBuckets[b].indexBuffer);
		EXPECT_EQ(parBuckets[b].bucketIndex, seqBuckets[b].bucketIndex);
		EXPECT_EQ(parBuckets[b].firstCommand, seqBuckets[b].firstCommand);
		EXPECT_EQ(parBuckets[b].maxDrawCount, seqBuckets[b].maxDrawCount);
		EXPECT_EQ(parBuckets[b].set1DescriptorSet, ctx.bindlessSceneDescriptorSet);
	}

	for (size_t i = 0; i < kCount; ++i)
	{
		EXPECT_EQ(parSys.GetGpuObjects()[i].bucketIndex, seqSys.GetGpuObjects()[i].bucketIndex);
		EXPECT_EQ(parSys.GetGpuObjects()[i].bucketFirstCommand, seqSys.GetGpuObjects()[i].bucketFirstCommand);
		EXPECT_NE(seqSys.GetGpuObjects()[i].bucketIndex, INVALID_MDI_BUCKET);
		EXPECT_EQ(parSys.GetMdiObjects()[i].materialIndex, seqSys.GetMdiObjects()[i].materialIndex);
	}

	// Verify A/B fallback (--no-mdi): produces 0 MDI buckets and regular DrawPackets.
	ctx.useMultiDrawIndirect = false;
	ctx.bindlessSceneDescriptorSet = {};
	seqSys.BuildDrawStreams(snapshot, ctx);
	EXPECT_EQ(seqSys.GetMdiBucketCount(), 0u);
	EXPECT_TRUE(seqSys.GetOpaqueStream()->GetMdiBuckets().empty());
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), kCount);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, MdiBucketOverflowFallsBackToPerPacketDraws)
{
	ResourceManager rm(nullptr);

	MaterialResourceCache opaqueMat{};
	opaqueMat.pipelineName = "GBuffer::Opaque";
	opaqueMat.alphaMode = EAlphaMode::Opaque;
	opaqueMat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	opaqueMat.bindlessIndex = 0u;
	const ResourceId opaqueMatId = rm.RegisterMaterialCacheForTest(opaqueMat);

	PipelineResourceCache opaquePipe{};
	opaquePipe.name = "GBuffer::Opaque";
	opaquePipe.layoutName = "Forward";
	opaquePipe.pipeline = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	opaquePipe.pipelineLayout = Handle(1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(opaquePipe);

	PipelineResourceCache mdiPipe{};
	mdiPipe.name = "GBuffer::OpaqueMDI";
	mdiPipe.layoutName = "GBuffer::MDI";
	mdiPipe.pipeline = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	mdiPipe.pipelineLayout = Handle(2u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(mdiPipe);

	constexpr size_t	kExtra = 5u;
	constexpr size_t	kTotal = MAX_MDI_BUCKETS + kExtra;
	RenderFrameSnapshot snapshot{};
	snapshot.renderables.reserve(kTotal);
	for (size_t i = 0; i < kTotal; ++i)
	{
		MeshResourceCache mesh{};
		mesh.vertexBuffer = Handle(static_cast<uint32_t>(i + 1u), 1u, static_cast<uint8_t>(HandleType::Buffer));
		mesh.indexBuffer = Handle(static_cast<uint32_t>(i + 1u), 1u, static_cast<uint8_t>(HandleType::Buffer));
		mesh.vertexCount = 3u;
		mesh.indexCount = 3u;
		mesh.boundsMin = Vector3(-0.5f);
		mesh.boundsMax = Vector3(0.5f);
		const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

		RenderableSnapshot item{};
		item.entityId = static_cast<uint32_t>(i + 1u);
		item.meshId = meshId;
		item.materialId = opaqueMatId;
		item.worldMatrix = Matrix4::Identity;
		item.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	// First MAX_MDI_BUCKETS go to MDI; the remaining kExtra must fall back to regular DrawPackets (no dropped geometry).
	EXPECT_EQ(sys.GetMdiBucketCount(), MAX_MDI_BUCKETS);
	EXPECT_EQ(sys.GetOpaqueStream()->GetMdiBuckets().size(), MAX_MDI_BUCKETS);
	EXPECT_EQ(sys.GetOpaqueStream()->Size(), kExtra);
	ASSERT_EQ(sys.GetGpuObjects().size(), kTotal);
	ASSERT_EQ(sys.GetMdiObjects().size(), kTotal);

	const auto view = sys.GetOpaqueStream()->Build();
	size_t	   fallbackCount = 0u;
	for (const DrawPacket& packet : view)
	{
		EXPECT_NE(packet.indirectCommandIndex, UINT32_MAX);
		ASSERT_LT(packet.indirectCommandIndex, sys.GetGpuObjects().size());
		EXPECT_EQ(sys.GetGpuObjects()[packet.indirectCommandIndex].bucketIndex, INVALID_MDI_BUCKET);
		++fallbackCount;
	}
	EXPECT_EQ(fallbackCount, kExtra);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, MdiSkipsMaterialsWithoutValidSetOrPipeline)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mdiMat{};
	mdiMat.pipelineName = "GBuffer::Opaque";
	mdiMat.alphaMode = EAlphaMode::Opaque;
	mdiMat.bindlessIndex = 3u;
	const ResourceId mdiMatId = rm.RegisterMaterialCacheForTest(mdiMat);

	MaterialResourceCache nonBindlessMat{};
	nonBindlessMat.pipelineName = "GBuffer::Opaque";
	nonBindlessMat.alphaMode = EAlphaMode::Opaque;
	nonBindlessMat.bindlessIndex = UINT32_MAX;
	const ResourceId nonBindlessMatId = rm.RegisterMaterialCacheForTest(nonBindlessMat);

	MaterialResourceCache terrainMat{};
	terrainMat.pipelineName = "GBuffer::Terrain";
	terrainMat.alphaMode = EAlphaMode::Opaque;
	terrainMat.bindlessIndex = 4u;
	const ResourceId terrainMatId = rm.RegisterMaterialCacheForTest(terrainMat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);
	regPipe("GBuffer::Terrain", 3u);

	RenderFrameSnapshot snapshot{};
	RenderableSnapshot	a{};
	a.entityId = 1u;
	a.meshId = meshId;
	a.materialId = mdiMatId;
	snapshot.renderables.push_back(a);

	RenderableSnapshot b{};
	b.entityId = 2u;
	b.meshId = meshId;
	b.materialId = nonBindlessMatId;
	snapshot.renderables.push_back(b);

	RenderableSnapshot c{};
	c.entityId = 3u;
	c.meshId = meshId;
	c.materialId = terrainMatId;
	c.flags = RenderableFlags::TerrainChunk;
	snapshot.renderables.push_back(c);

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevTess = settings.enableTessellation;
	settings.enableGPUCulling = true;
	settings.enableTessellation = false;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(sys.GetMdiBucketCount(), 1u);
	EXPECT_EQ(sys.GetOpaqueStream()->Size(), 2u);
	ASSERT_EQ(sys.GetGpuObjects().size(), 3u);
	ASSERT_EQ(sys.GetMdiObjects().size(), 3u);
	EXPECT_NE(sys.GetGpuObjects()[0].bucketIndex, INVALID_MDI_BUCKET);
	EXPECT_EQ(sys.GetGpuObjects()[1].bucketIndex, INVALID_MDI_BUCKET);
	EXPECT_EQ(sys.GetGpuObjects()[2].bucketIndex, INVALID_MDI_BUCKET);

	settings.enableGPUCulling = prevGpuCull;
	settings.enableTessellation = prevTess;
}

TEST(RenderSystemParallelTest, InstancedBatchingGroupsRepeatedMeshesAndMatchesParallel)
{
	ResourceManager rm(nullptr);

	auto regMesh = [&](const uint32_t vbId, const uint32_t ibId) {
		MeshResourceCache mesh{};
		mesh.vertexBuffer = Handle(vbId, 1u, static_cast<uint8_t>(HandleType::Buffer));
		mesh.indexBuffer = Handle(ibId, 1u, static_cast<uint8_t>(HandleType::Buffer));
		mesh.vertexCount = 3u;
		mesh.indexCount = 3u;
		mesh.boundsMin = Vector3(-0.5f);
		mesh.boundsMax = Vector3(0.5f);
		return rm.RegisterMeshCacheForTest(mesh);
	};

	const ResourceId treeSubmeshes[3] = {regMesh(1u, 2u), regMesh(1u, 2u), regMesh(1u, 2u)};
	const ResourceId singletonMesh = regMesh(1u, 2u);

	auto regMat = [&](const char* pipeName, const uint32_t bindlessIdx) {
		MaterialResourceCache m{};
		m.pipelineName = pipeName;
		m.alphaMode = EAlphaMode::Opaque;
		m.descriptorSetHandle = Handle(10u + bindlessIdx, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
		m.bindlessIndex = bindlessIdx;
		return rm.RegisterMaterialCacheForTest(m);
	};
	const ResourceId trunkMat = regMat("GBuffer::Opaque", 0u);
	const ResourceId leafMat = regMat("GBuffer::Masked", 1u);
	const ResourceId uniqueMat = regMat("GBuffer::Opaque", 2u);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::Masked", 2u);
	regPipe("GBuffer::OpaqueInstanced", 3u);
	regPipe("GBuffer::MaskedInstanced", 4u);
	regPipe("GBuffer::OpaqueMDI", 5u);
	regPipe("GBuffer::MaskedMDI", 6u);

	// 400 scattered trees x 3 submeshes = 1,200 instanced renderables + 1 unique singleton.
	RenderFrameSnapshot snapshot{};
	uint32_t			nextId = 1u;
	for (uint32_t t = 0u; t < 400u; ++t)
	{
		const Matrix4 world = Matrix4::Identity.Translate(static_cast<float>(t) * 0.001f, 0.0f, 0.0f);
		for (uint32_t s = 0u; s < 3u; ++s)
		{
			RenderableSnapshot item{};
			item.entityId = nextId++;
			item.meshId = treeSubmeshes[s];
			item.materialId = (s == 2u) ? leafMat : trunkMat;
			item.worldMatrix = world;
			item.prevWorldMatrix = world;
			snapshot.renderables.push_back(item);
		}
	}
	{
		RenderableSnapshot singleton{};
		singleton.entityId = nextId++;
		singleton.meshId = singletonMesh;
		singleton.materialId = uniqueMat;
		singleton.worldMatrix = Matrix4::Identity;
		singleton.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(singleton);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.reflectionViewProj = Matrix4::Identity;
	ctx.reflectionEnabled = true;
	ctx.refractionEnabled = true;
	ctx.useMultiDrawIndirect = true;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGlobalDescriptorSet = Handle(101u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGlobalDescriptorSet = Handle(102u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.gpuInstanceDescriptorSet = Handle(301u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGpuInstanceDescriptorSet = Handle(302u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGpuInstanceDescriptorSet = Handle(303u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	// 400 trees x 3 submeshes -> 3 instanced batches (1 per submesh); 1 singleton -> 1 MDI bucket.
	EXPECT_EQ(seqSys.GetInstancedBatchCount(), 3u);
	EXPECT_EQ(parSys.GetInstancedBatchCount(), 3u);
	EXPECT_EQ(seqSys.GetInstancedObjectCount(), 1200u);
	EXPECT_EQ(parSys.GetInstancedObjectCount(), 1200u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 3u);
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 3u);
	EXPECT_EQ(seqSys.GetMdiBucketCount(), 1u);
	EXPECT_EQ(parSys.GetMdiBucketCount(), 1u);

	// Reflection and refraction reuse the same 3 GPU-instanced batches and 1 MDI bucket.
	EXPECT_EQ(seqSys.GetWaterReflectionStream()->Size(), 3u);
	EXPECT_EQ(seqSys.GetWaterRefractionStream()->Size(), 3u);
	EXPECT_EQ(parSys.GetWaterReflectionStream()->Size(), 3u);
	EXPECT_EQ(parSys.GetWaterRefractionStream()->Size(), 3u);
	EXPECT_EQ(seqSys.GetWaterReflectionStream()->GetMdiBuckets().size(), 1u);
	EXPECT_EQ(seqSys.GetWaterRefractionStream()->GetMdiBuckets().size(), 1u);
	EXPECT_EQ(parSys.GetWaterReflectionStream()->GetMdiBuckets().size(), 1u);
	EXPECT_EQ(parSys.GetWaterRefractionStream()->GetMdiBuckets().size(), 1u);
	EXPECT_EQ(seqSys.GetInstanceData().size(), 1200u);
	EXPECT_EQ(parSys.GetInstanceData().size(), 1200u);

	auto expectStreamsEqual = [](DrawStream* seqStream, DrawStream* parStream) {
		const auto seqView = seqStream->Build();
		const auto parView = parStream->Build();
		auto	   seqIt = seqView.begin();
		auto	   parIt = parView.begin();
		while (seqIt != seqView.end() && parIt != parView.end())
		{
			EXPECT_EQ(parIt->pipeline, seqIt->pipeline);
			EXPECT_EQ(parIt->vertexBuffer, seqIt->vertexBuffer);
			EXPECT_EQ(parIt->indexBuffer, seqIt->indexBuffer);
			EXPECT_EQ(parIt->indexCount, seqIt->indexCount);
			EXPECT_EQ(parIt->instanceCount, seqIt->instanceCount);
			EXPECT_EQ(parIt->firstInstance, seqIt->firstInstance);
			EXPECT_EQ(parIt->indirectCommandIndex, seqIt->indirectCommandIndex);
			EXPECT_EQ(parIt->useInstancedIndirectBuffer, seqIt->useInstancedIndirectBuffer);
			EXPECT_EQ(parIt->descriptorSetCount, seqIt->descriptorSetCount);
			for (uint32_t s = 0u; s < seqIt->descriptorSetCount; ++s)
				EXPECT_EQ(parIt->descriptorSets[s], seqIt->descriptorSets[s]);
			++seqIt;
			++parIt;
		}
		EXPECT_EQ(seqIt, seqView.end());
		EXPECT_EQ(parIt, parView.end());
	};
	expectStreamsEqual(seqSys.GetOpaqueStream(), parSys.GetOpaqueStream());
	expectStreamsEqual(seqSys.GetWaterReflectionStream(), parSys.GetWaterReflectionStream());
	expectStreamsEqual(seqSys.GetWaterRefractionStream(), parSys.GetWaterRefractionStream());

	// Sequential vs parallel equivalence on GPU cull object metadata and instance buffers.
	ASSERT_EQ(seqSys.GetGpuObjects().size(), parSys.GetGpuObjects().size());
	ASSERT_EQ(seqSys.GetInstanceData().size(), parSys.GetInstanceData().size());
	for (size_t i = 0; i < seqSys.GetGpuObjects().size(); ++i)
	{
		EXPECT_EQ(parSys.GetGpuObjects()[i].instanceBatchIndex, seqSys.GetGpuObjects()[i].instanceBatchIndex);
		EXPECT_EQ(parSys.GetGpuObjects()[i].instanceBatchFirstInstance, seqSys.GetGpuObjects()[i].instanceBatchFirstInstance);
		EXPECT_EQ(parSys.GetGpuObjects()[i].instanceSourceIndex, seqSys.GetGpuObjects()[i].instanceSourceIndex);
		EXPECT_EQ(parSys.GetGpuObjects()[i].bucketIndex, seqSys.GetGpuObjects()[i].bucketIndex);
	}
	for (size_t i = 0; i < seqSys.GetInstanceData().size(); ++i)
	{
		EXPECT_EQ(std::memcmp(&parSys.GetInstanceData()[i], &seqSys.GetInstanceData()[i], sizeof(InstanceData)), 0);
	}

	// Verify A/B fallback (--no-instancing): 0 instanced batches, all routed to MDI.
	ctx.enableInstancing = false;
	ctx.cpuInstanceDescriptorSet = {};
	ctx.gpuInstanceDescriptorSet = {};
	seqSys.BuildDrawStreams(snapshot, ctx);
	EXPECT_EQ(seqSys.GetInstancedBatchCount(), 0u);
	EXPECT_EQ(seqSys.GetInstancedObjectCount(), 0u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(seqSys.GetMdiBucketCount(), 2u);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, InstancedBatchingWithoutGpuCullUsesDirectInstancedDraws)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueInstanced", 2u);

	RenderFrameSnapshot snapshot{};
	for (uint32_t i = 0u; i < 10u; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = matId;
		item.worldMatrix = Matrix4::Identity.Translate(static_cast<float>(i) * 0.01f, 0.0f, 0.0f);
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = false;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(sys.GetInstancedBatchCount(), 0u);
	EXPECT_EQ(sys.GetInstancedObjectCount(), 10u);
	ASSERT_EQ(sys.GetOpaqueStream()->Size(), 1u);
	EXPECT_EQ(sys.GetInstanceData().size(), 10u);

	const auto view = sys.GetOpaqueStream()->Build();
	const DrawPacket& packet = *view.begin();
	EXPECT_FALSE(packet.useInstancedIndirectBuffer);
	EXPECT_EQ(packet.indirectCommandIndex, UINT32_MAX);
	EXPECT_EQ(packet.instanceCount, 10u);
	EXPECT_EQ(packet.firstInstance, 0u);
	EXPECT_EQ(packet.descriptorSets[2], ctx.cpuInstanceDescriptorSet);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, InstancedBatchOverflowFallsBackWithoutDroppingGeometry)
{
	ResourceManager rm(nullptr);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = UINT32_MAX;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueInstanced", 2u);

	constexpr uint32_t	kExtraBatches = 3u;
	constexpr uint32_t	kTotalBatches = MAX_INSTANCE_BATCHES + kExtraBatches;
	RenderFrameSnapshot snapshot{};
	uint32_t			nextId = 1u;
	for (uint32_t b = 0u; b < kTotalBatches; ++b)
	{
		MeshResourceCache mesh{};
		mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
		mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
		mesh.vertexCount = 3u;
		mesh.indexCount = 3u;
		mesh.boundsMin = Vector3(-0.5f);
		mesh.boundsMax = Vector3(0.5f);
		const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

		for (uint32_t k = 0u; k < 2u; ++k)
		{
			RenderableSnapshot item{};
			item.entityId = nextId++;
			item.meshId = meshId;
			item.materialId = matId;
			snapshot.renderables.push_back(item);
		}
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.gpuInstanceDescriptorSet = Handle(301u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(sys.GetInstancedBatchCount(), MAX_INSTANCE_BATCHES);
	EXPECT_EQ(sys.GetInstancedObjectCount(), MAX_INSTANCE_BATCHES * 2u);
	// MAX_INSTANCE_BATCHES instanced packets + (kExtraBatches * 2) fallback packets.
	EXPECT_EQ(sys.GetOpaqueStream()->Size(), MAX_INSTANCE_BATCHES + kExtraBatches * 2u);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, InstancedGpuCullInactiveFallsBackToDirectInstancedDraws)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueInstanced", 2u);

	RenderFrameSnapshot snapshot{};
	for (uint32_t i = 0u; i < 6u; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = matId;
		item.worldMatrix = Matrix4::Identity;
		item.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.gpuCullActive = false;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.gpuInstanceDescriptorSet = Handle(301u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(sys.GetInstancedBatchCount(), 0u);
	EXPECT_EQ(sys.GetInstancedObjectCount(), 6u);
	EXPECT_TRUE(sys.GetGpuObjects().empty());
	ASSERT_EQ(sys.GetOpaqueStream()->Size(), 1u);
	const auto		  view = sys.GetOpaqueStream()->Build();
	const DrawPacket& packet = *view.begin();
	EXPECT_FALSE(packet.useInstancedIndirectBuffer);
	EXPECT_EQ(packet.instanceCount, 6u);
	EXPECT_EQ(packet.descriptorSets[2], ctx.cpuInstanceDescriptorSet);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, InstancedParallelOverflowBeyondMaxGpuCullObjectsMatchesSequential)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueInstanced", 2u);

	constexpr uint32_t	kExtra = 10u;
	constexpr uint32_t	kTotal = MAX_GPU_CULL_OBJECTS + kExtra;
	RenderFrameSnapshot snapshot{};
	snapshot.renderables.reserve(kTotal);
	for (uint32_t i = 0u; i < kTotal; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = matId;
		item.worldMatrix = Matrix4::Identity;
		item.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.gpuCullActive = true;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.gpuInstanceDescriptorSet = Handle(301u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(seqSys.GetGpuObjects().size(), MAX_GPU_CULL_OBJECTS);
	EXPECT_EQ(parSys.GetGpuObjects().size(), MAX_GPU_CULL_OBJECTS);
	EXPECT_EQ(seqSys.GetInstancedBatchCount(), 1u);
	EXPECT_EQ(parSys.GetInstancedBatchCount(), 1u);
	EXPECT_EQ(seqSys.GetInstancedObjectCount(), MAX_GPU_CULL_OBJECTS);
	EXPECT_EQ(parSys.GetInstancedObjectCount(), MAX_GPU_CULL_OBJECTS);
	// 1 instanced indirect batch + kExtra direct fallback packets (zero dropped geometry).
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 1u + kExtra);
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 1u + kExtra);
	EXPECT_EQ(seqSys.GetInstanceData().size(), MAX_GPU_CULL_OBJECTS);
	EXPECT_EQ(parSys.GetInstanceData().size(), MAX_GPU_CULL_OBJECTS);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, TerrainChunksBatchIntoSingleMdiBucketAndMatchParallel)
{
	ResourceManager rm(nullptr);

	const Handle uberVb(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	const Handle uberIb(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	const Handle terrainSet(50u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	MaterialResourceCache terrainMat{};
	terrainMat.pipelineName = "GBuffer::Terrain";
	terrainMat.alphaMode = EAlphaMode::Opaque;
	terrainMat.descriptorSetHandle = terrainSet;
	const ResourceId terrainMatId = rm.RegisterMaterialCacheForTest(terrainMat);

	MaterialResourceCache opaqueMat{};
	opaqueMat.pipelineName = "GBuffer::Opaque";
	opaqueMat.alphaMode = EAlphaMode::Opaque;
	opaqueMat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	opaqueMat.bindlessIndex = 1u;
	const ResourceId opaqueMatId = rm.RegisterMaterialCacheForTest(opaqueMat);

	auto regPipe = [&](const char* name, const char* layoutName, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = layoutName;
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", "GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", "GBuffer::MDI", 2u);
	regPipe("GBuffer::Terrain", "GBuffer::Terrain", 3u);
	regPipe("GBuffer::TerrainTess", "GBuffer::Terrain", 4u);
	regPipe("GBuffer::TerrainMDI", "GBuffer::TerrainMDI", 5u);
	regPipe("GBuffer::TerrainTessMDI", "GBuffer::TerrainMDI", 6u);

	constexpr size_t	kTerrainChunks = 1024u; // Hits kParallelThreshold
	RenderFrameSnapshot snapshot{};
	snapshot.renderables.reserve(kTerrainChunks + 2u);

	for (size_t i = 0; i < kTerrainChunks; ++i)
	{
		MeshResourceCache chunkMesh{};
		chunkMesh.vertexBuffer = uberVb;
		chunkMesh.indexBuffer = uberIb;
		chunkMesh.vertexCount = 81u;
		chunkMesh.indexCount = 384u;
		chunkMesh.firstIndex = static_cast<uint32_t>(i * 384u);
		chunkMesh.vertexOffset = static_cast<int32_t>(i * 81u);
		chunkMesh.boundsMin = Vector3(-1.0f);
		chunkMesh.boundsMax = Vector3(1.0f);
		const ResourceId chunkMeshId = rm.RegisterMeshCacheForTest(chunkMesh);

		RenderableSnapshot item{};
		item.entityId = static_cast<uint32_t>(i + 1u);
		item.meshId = chunkMeshId;
		item.materialId = terrainMatId;
		item.flags = RenderableFlags::TerrainChunk;
		item.worldMatrix = Matrix4::Identity;
		item.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevTess = settings.enableTessellation;
	const bool prevTessSupported = settings.tessellationSupported;
	settings.enableGPUCulling = true;
	settings.tessellationSupported = true;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.globalDynamicOffsets = {256u, 192u, 0u, 0u};
	ctx.globalDynamicOffsetCount = 2u;

	// 1. Without tessellation -> single GBuffer::TerrainMDI bucket, seq == par.
	settings.enableTessellation = false;
	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 0u);
	ASSERT_EQ(seqSys.GetMdiBucketCount(), 1u);
	ASSERT_EQ(parSys.GetMdiBucketCount(), 1u);
	const auto& seqNoTess = seqSys.GetOpaqueStream()->GetMdiBuckets()[0];
	const auto& parNoTess = parSys.GetOpaqueStream()->GetMdiBuckets()[0];
	EXPECT_EQ(seqNoTess.pipeline.GetId(), 5u);
	EXPECT_EQ(seqNoTess.set1DescriptorSet, terrainSet);
	EXPECT_EQ(seqNoTess.maxDrawCount, kTerrainChunks);
	EXPECT_EQ(parNoTess.pipeline, seqNoTess.pipeline);
	EXPECT_EQ(parNoTess.set1DescriptorSet, seqNoTess.set1DescriptorSet);
	EXPECT_EQ(parNoTess.vertexBuffer, seqNoTess.vertexBuffer);
	EXPECT_EQ(parNoTess.indexBuffer, seqNoTess.indexBuffer);
	EXPECT_EQ(parNoTess.firstCommand, seqNoTess.firstCommand);
	EXPECT_EQ(parNoTess.maxDrawCount, seqNoTess.maxDrawCount);
	EXPECT_EQ(seqSys.GetMdiObjects().size(), seqSys.GetGpuObjects().size());
	EXPECT_EQ(parSys.GetMdiObjects().size(), parSys.GetGpuObjects().size());

	// 2. With tessellation -> single GBuffer::TerrainTessMDI bucket, seq == par.
	settings.enableTessellation = true;
	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 0u);
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 0u);
	ASSERT_EQ(seqSys.GetMdiBucketCount(), 1u);
	ASSERT_EQ(parSys.GetMdiBucketCount(), 1u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].pipeline.GetId(), 6u);
	EXPECT_EQ(parSys.GetOpaqueStream()->GetMdiBuckets()[0].pipeline.GetId(), 6u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].set1DescriptorSet, terrainSet);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].maxDrawCount, kTerrainChunks);

	// 3. Coexistence with BindlessScene opaque item + non-identity terrain fallback.
	MeshResourceCache opaqueMesh{};
	opaqueMesh.vertexBuffer = uberVb;
	opaqueMesh.indexBuffer = uberIb;
	opaqueMesh.vertexCount = 3u;
	opaqueMesh.indexCount = 3u;
	opaqueMesh.boundsMin = Vector3(-0.5f);
	opaqueMesh.boundsMax = Vector3(0.5f);
	const ResourceId opaqueMeshId = rm.RegisterMeshCacheForTest(opaqueMesh);

	RenderableSnapshot opaqueItem{};
	opaqueItem.entityId = static_cast<uint32_t>(kTerrainChunks + 1u);
	opaqueItem.meshId = opaqueMeshId;
	opaqueItem.materialId = opaqueMatId;
	opaqueItem.worldMatrix = Matrix4::Identity;
	opaqueItem.prevWorldMatrix = Matrix4::Identity;
	snapshot.renderables.push_back(opaqueItem);

	RenderableSnapshot movedTerrain{};
	movedTerrain.entityId = static_cast<uint32_t>(kTerrainChunks + 2u);
	movedTerrain.meshId = opaqueMeshId;
	movedTerrain.materialId = terrainMatId;
	movedTerrain.flags = RenderableFlags::TerrainChunk;
	movedTerrain.worldMatrix = Matrix4::TRS(Vector3(1.0f, 0.0f, 0.0f), Quaternion::Identity, Vector3::One);
	movedTerrain.prevWorldMatrix = movedTerrain.worldMatrix;
	snapshot.renderables.push_back(movedTerrain);

	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	ASSERT_EQ(seqSys.GetMdiBucketCount(), 2u);
	ASSERT_EQ(parSys.GetMdiBucketCount(), 2u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 1u); // movedTerrain falls back to per-packet draw
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 1u);
	EXPECT_EQ(seqSys.GetMdiObjects().size(), seqSys.GetGpuObjects().size());
	EXPECT_EQ(parSys.GetMdiObjects().size(), parSys.GetGpuObjects().size());

	const auto& mixedBuckets = seqSys.GetOpaqueStream()->GetMdiBuckets();
	EXPECT_EQ(mixedBuckets[0].pipeline.GetId(), 2u);
	EXPECT_EQ(mixedBuckets[0].set1DescriptorSet, ctx.bindlessSceneDescriptorSet);
	EXPECT_EQ(mixedBuckets[0].maxDrawCount, 1u);
	EXPECT_EQ(mixedBuckets[1].pipeline.GetId(), 6u);
	EXPECT_EQ(mixedBuckets[1].set1DescriptorSet, terrainSet);
	EXPECT_EQ(mixedBuckets[1].maxDrawCount, kTerrainChunks);

	// 4. Terrain MDI works even when bindlessSceneDescriptorSet is unavailable (useMdi && !useBindlessMdi).
	ctx.bindlessSceneDescriptorSet = {};
	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);
	ASSERT_EQ(seqSys.GetMdiBucketCount(), 1u);
	ASSERT_EQ(parSys.GetMdiBucketCount(), 1u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].pipeline.GetId(), 6u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].set1DescriptorSet, terrainSet);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].maxDrawCount, kTerrainChunks);
	EXPECT_EQ(parSys.GetOpaqueStream()->GetMdiBuckets()[0].maxDrawCount, kTerrainChunks);
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), 2u); // opaqueItem + movedTerrain fall back to DrawPackets
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), 2u);
	EXPECT_TRUE(seqSys.GetMdiObjects().empty());
	EXPECT_TRUE(parSys.GetMdiObjects().empty());

	// 5. --no-mdi fallback produces 0 buckets and emits all terrain + opaque draws as DrawPackets.
	ctx.useMultiDrawIndirect = false;
	ctx.bindlessSceneDescriptorSet = {};
	seqSys.BuildDrawStreams(snapshot, ctx);
	EXPECT_EQ(seqSys.GetMdiBucketCount(), 0u);
	EXPECT_TRUE(seqSys.GetOpaqueStream()->GetMdiBuckets().empty());
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), kTerrainChunks + 2u);

	settings.enableGPUCulling = prevGpuCull;
	settings.enableTessellation = prevTess;
	settings.tessellationSupported = prevTessSupported;
}

TEST(RenderSystemParallelTest, TerrainMdiParallelOverflowBeyondMaxGpuCullObjectsMatchesSequential)
{
	ResourceManager rm(nullptr);

	const Handle uberVb(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	const Handle uberIb(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	const Handle terrainSet(50u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	MeshResourceCache chunkMesh{};
	chunkMesh.vertexBuffer = uberVb;
	chunkMesh.indexBuffer = uberIb;
	chunkMesh.vertexCount = 81u;
	chunkMesh.indexCount = 384u;
	chunkMesh.boundsMin = Vector3(-1.0f);
	chunkMesh.boundsMax = Vector3(1.0f);
	const ResourceId chunkMeshId = rm.RegisterMeshCacheForTest(chunkMesh);

	MaterialResourceCache terrainMat{};
	terrainMat.pipelineName = "GBuffer::Terrain";
	terrainMat.alphaMode = EAlphaMode::Opaque;
	terrainMat.descriptorSetHandle = terrainSet;
	const ResourceId terrainMatId = rm.RegisterMaterialCacheForTest(terrainMat);

	auto regPipe = [&](const char* name, const char* layoutName, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = layoutName;
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Terrain", "GBuffer::Terrain", 3u);
	regPipe("GBuffer::TerrainMDI", "GBuffer::TerrainMDI", 5u);

	constexpr size_t	kExtra = 16u;
	constexpr size_t	kTotal = MAX_GPU_CULL_OBJECTS + kExtra;
	RenderFrameSnapshot snapshot{};
	snapshot.renderables.reserve(kTotal);
	for (size_t i = 0; i < kTotal; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = static_cast<uint32_t>(i + 1u);
		item.meshId = chunkMeshId;
		item.materialId = terrainMatId;
		item.flags = RenderableFlags::TerrainChunk;
		item.worldMatrix = Matrix4::Identity;
		item.prevWorldMatrix = Matrix4::Identity;
		snapshot.renderables.push_back(item);
	}

	auto& settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevTess = settings.enableTessellation;
	settings.enableGPUCulling = true;
	settings.enableTessellation = false;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(seqSys.GetGpuObjects().size(), MAX_GPU_CULL_OBJECTS);
	EXPECT_EQ(parSys.GetGpuObjects().size(), MAX_GPU_CULL_OBJECTS);
	ASSERT_EQ(seqSys.GetMdiBucketCount(), 1u);
	ASSERT_EQ(parSys.GetMdiBucketCount(), 1u);
	EXPECT_EQ(seqSys.GetOpaqueStream()->GetMdiBuckets()[0].maxDrawCount, MAX_GPU_CULL_OBJECTS);
	EXPECT_EQ(parSys.GetOpaqueStream()->GetMdiBuckets()[0].maxDrawCount, MAX_GPU_CULL_OBJECTS);
	// kExtra overflow chunks must fall back to direct draws in BOTH sequential and parallel (zero dropped geometry).
	EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), kExtra);
	EXPECT_EQ(parSys.GetOpaqueStream()->Size(), kExtra);

	const auto seqView = seqSys.GetOpaqueStream()->Build();
	for (const DrawPacket& packet : seqView)
		EXPECT_EQ(packet.indirectCommandIndex, UINT32_MAX);

	const auto parView = parSys.GetOpaqueStream()->Build();
	for (const DrawPacket& packet : parView)
		EXPECT_EQ(packet.indirectCommandIndex, UINT32_MAX);

	settings.enableGPUCulling = prevGpuCull;
	settings.enableTessellation = prevTess;
}

TEST(RenderSystemParallelTest, FullGpuCullingSkipsCpuFrustumCullingForOpaqueObjects)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);

	RenderFrameSnapshot snapshot{};
	// 0: inside frustum, 1: far behind camera, 2: far to the right
	const Vector3 positions[3] = {
		Vector3(0.0f, 0.0f, -5.0f),
		Vector3(0.0f, 0.0f, 50.0f),
		Vector3(200.0f, 0.0f, -5.0f),
	};
	for (uint32_t i = 0u; i < 3u; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = matId;
		item.worldMatrix = Matrix4::Identity.Translate(positions[i].GetX(), positions[i].GetY(), positions[i].GetZ());
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevValidate = settings.validateGPUCulling;
	settings.enableGPUCulling = true;
	settings.validateGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
	ctx.reflectionViewProj = ctx.mainViewProj;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	EXPECT_EQ(sys.GetCpuFrustumCulledOpaque(), 0u);
	ASSERT_EQ(sys.GetGpuObjects().size(), 3u);
	constexpr uint32_t kAllViews = GpuCullViewBits::Main | GpuCullViewBits::WaterReflection | GpuCullViewBits::WaterRefraction;
	for (const GpuCullObjectData& obj : sys.GetGpuObjects())
		EXPECT_EQ(obj.viewMask, kAllViews);

	ASSERT_EQ(sys.GetCpuFrustumVisible().size(), 3u);
	EXPECT_EQ(sys.GetCpuFrustumVisible()[0], 1u);
	EXPECT_EQ(sys.GetCpuFrustumVisible()[1], 0u);
	EXPECT_EQ(sys.GetCpuFrustumVisible()[2], 0u);

	settings.enableGPUCulling = prevGpuCull;
	settings.validateGPUCulling = prevValidate;
}

TEST(RenderSystemParallelTest, PersistentGpuSceneZeroReuploadsDuringCameraMotion)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshA = rm.RegisterMeshCacheForTest(mesh);
	const ResourceId meshB = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);
	regPipe("GBuffer::OpaqueInstanced", 3u);

	RenderFrameSnapshot snapshot{};
	for (uint32_t i = 0u; i < 4u; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = (i < 3u) ? meshA : meshB; // 3 instanced + 1 MDI singleton
		item.materialId = matId;
		item.worldMatrix = Matrix4::Identity.Translate(static_cast<float>(i) * 2.0f, 0.0f, -5.0f);
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
	ctx.reflectionViewProj = ctx.mainViewProj;
	ctx.reflectionEnabled = true;
	ctx.refractionEnabled = true;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGlobalDescriptorSet = Handle(101u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGlobalDescriptorSet = Handle(102u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.gpuInstanceDescriptorSet = Handle(301u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGpuInstanceDescriptorSet = Handle(302u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGpuInstanceDescriptorSet = Handle(303u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	// Frame 1: cold build marks buffers dirty.
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_TRUE(sys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(sys.ConsumeMdiObjectsDirty());
	EXPECT_TRUE(sys.ConsumeInstanceDataDirty());

	// Frames 2..5: move camera, toggle water views, rotate dynamic offsets & descriptor sets.
	for (uint32_t f = 1u; f <= 4u; ++f)
	{
		ctx.cameraPosition = Vector3(static_cast<float>(f) * 10.0f, 5.0f, static_cast<float>(f) * -3.0f);
		ctx.mainViewProj = Matrix4::Perspective(60.0f, 1.0f, 0.1f, 100.0f) * Matrix4::Identity.Translate(-ctx.cameraPosition.GetX(), 0.0f, 0.0f);
		ctx.reflectionEnabled = (f % 2u) == 0u;
		ctx.refractionEnabled = (f % 3u) != 0u;
		ctx.globalDynamicOffsets[0] = f * 256u;
		ctx.globalDynamicOffsetCount = 1u;
		ctx.bindlessSceneDescriptorSet = Handle(200u + f, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
		ctx.gpuInstanceDescriptorSet = Handle(310u + f, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

		sys.BuildDrawStreams(snapshot, ctx);
		sys.CommitFrameHistory(snapshot);

		EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
		EXPECT_FALSE(sys.ConsumeGpuObjectsDirty());
		EXPECT_FALSE(sys.ConsumeMdiObjectsDirty());
		EXPECT_FALSE(sys.ConsumeInstanceDataDirty());
		EXPECT_EQ(sys.GetOpaqueStream()->GetMdiBuckets()[0].set1DescriptorSet, ctx.bindlessSceneDescriptorSet);
		EXPECT_EQ(sys.GetOpaqueStream()->GetMdiBuckets()[0].dynamicOffsets[0], f * 256u);
	}

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, PersistentGpuSceneDirtyTracksMovedAddedRemovedObjects)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);

	RenderFrameSnapshot snapshot{};
	RenderableSnapshot	item0{};
	item0.entityId = 1u;
	item0.meshId = meshId;
	item0.materialId = matId;
	item0.worldMatrix = Matrix4::Identity;
	item0.prevWorldMatrix = Matrix4::Identity;
	snapshot.renderables.push_back(item0);

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	// Cold build.
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_TRUE(sys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(sys.ConsumeMdiObjectsDirty());

	// Move object 0 -> in-place update, NO rebuild, dirty flags raised.
	snapshot.renderables[0].worldMatrix = Matrix4::Identity.Translate(5.0f, 0.0f, 0.0f);
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_TRUE(sys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(sys.ConsumeMdiObjectsDirty());
	EXPECT_FLOAT_EQ(sys.GetGpuObjects()[0].worldMatrix.GetTranslation().GetX(), 5.0f);
	EXPECT_FLOAT_EQ(sys.GetMdiObjects()[0].model.GetTranslation().GetX(), 5.0f);

	// Settle prevWorldMatrix -> updates prevModel only (mdi dirty, gpuObj clean).
	snapshot.renderables[0].prevWorldMatrix = snapshot.renderables[0].worldMatrix;
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_FALSE(sys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(sys.ConsumeMdiObjectsDirty());

	// Next static frame -> zero rebuilds, zero uploads.
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_FALSE(sys.ConsumeGpuObjectsDirty());
	EXPECT_FALSE(sys.ConsumeMdiObjectsDirty());

	// Add a new object -> clean rebuild.
	RenderableSnapshot item1 = item0;
	item1.entityId = 2u;
	snapshot.renderables.push_back(item1);
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 2u);
	EXPECT_EQ(sys.GetGpuObjects().size(), 2u);
	EXPECT_TRUE(sys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(sys.ConsumeMdiObjectsDirty());

	// Static again -> zero uploads.
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 2u);
	EXPECT_FALSE(sys.ConsumeGpuObjectsDirty());
	EXPECT_FALSE(sys.ConsumeMdiObjectsDirty());

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, PersistentGpuSceneParallelMatchesSequentialAcrossStaticAndDirtyFrames)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "Test";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);

	RenderFrameSnapshot snapshot{};
	constexpr uint32_t	kCount = 1500u;
	for (uint32_t i = 0u; i < kCount; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = matId;
		item.worldMatrix = Matrix4::Identity.Translate(static_cast<float>(i % 20u) - 10.0f, 0.0f, -5.0f - static_cast<float>(i / 20u));
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevValidate = settings.validateGPUCulling;
	settings.enableGPUCulling = true;
	settings.validateGPUCulling = true;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	// Cold build.
	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);
	seqSys.CommitFrameHistory(snapshot);
	parSys.CommitFrameHistory(snapshot);
	EXPECT_EQ(seqSys.ConsumeGpuObjectsDirty(), parSys.ConsumeGpuObjectsDirty());
	EXPECT_EQ(seqSys.GetCpuFrustumVisible(), parSys.GetCpuFrustumVisible());

	// Warm static frame.
	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);
	EXPECT_FALSE(seqSys.ConsumeGpuObjectsDirty());
	EXPECT_FALSE(parSys.ConsumeGpuObjectsDirty());
	EXPECT_EQ(seqSys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_EQ(parSys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_EQ(seqSys.GetCpuFrustumVisible(), parSys.GetCpuFrustumVisible());

	// Dirty transform frame.
	snapshot.renderables[777].worldMatrix = Matrix4::Identity.Translate(123.0f, 0.0f, -10.0f);
	seqSys.BuildDrawStreams(snapshot, ctx);
	parSys.BuildDrawStreams(snapshot, ctx);
	EXPECT_TRUE(seqSys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(parSys.ConsumeGpuObjectsDirty());
	EXPECT_EQ(seqSys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_EQ(parSys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_EQ(seqSys.GetCpuFrustumVisible(), parSys.GetCpuFrustumVisible());
	EXPECT_EQ(std::memcmp(seqSys.GetGpuObjects().data(), parSys.GetGpuObjects().data(), kCount * sizeof(GpuCullObjectData)), 0);

	settings.enableGPUCulling = prevGpuCull;
	settings.validateGPUCulling = prevValidate;
}

TEST(RenderSystemParallelTest, MultiViewGpuCullingPopulatesReflectionAndRefractionMdiAndInstancing)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId instMesh = rm.RegisterMeshCacheForTest(mesh);
	const ResourceId mdiMesh = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mdiMat{};
	mdiMat.pipelineName = "GBuffer::Opaque";
	mdiMat.alphaMode = EAlphaMode::Opaque;
	mdiMat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mdiMat.bindlessIndex = 0u;
	const ResourceId mdiMatId = rm.RegisterMaterialCacheForTest(mdiMat);

	MaterialResourceCache directMat{};
	directMat.pipelineName = "Forward::PBR";
	directMat.alphaMode = EAlphaMode::Opaque;
	directMat.descriptorSetHandle = Handle(11u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const ResourceId directMatId = rm.RegisterMaterialCacheForTest(directMat);

	auto regPipe = [&](const char* name, const uint32_t id, const char* layoutName) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = layoutName;
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u, "GBuffer::Standard");
	regPipe("GBuffer::OpaqueMDI", 2u, "GBuffer::Standard");
	regPipe("GBuffer::OpaqueInstanced", 3u, "GBuffer::Standard");
	regPipe("Forward::PBR", 4u, "Forward::PBR");

	RenderFrameSnapshot snapshot{};
	// 2 repeated -> GPU instanced, 1 singleton -> MDI, 1 Forward::PBR -> direct indirect
	for (uint32_t i = 0u; i < 4u; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = (i < 2u) ? instMesh : mdiMesh;
		item.materialId = (i < 3u) ? mdiMatId : directMatId;
		item.worldMatrix = Matrix4::Identity.Translate(static_cast<float>(i), 0.0f, -5.0f);
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.reflectionViewProj = Matrix4::Identity;
	ctx.reflectionEnabled = true;
	ctx.refractionEnabled = true;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.enableInstancing = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGlobalDescriptorSet = Handle(101u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGlobalDescriptorSet = Handle(102u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.pointLightDescriptorSet = Handle(103u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.forwardIblDescriptorSet = Handle(104u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.cpuInstanceDescriptorSet = Handle(300u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.gpuInstanceDescriptorSet = Handle(301u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGpuInstanceDescriptorSet = Handle(302u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGpuInstanceDescriptorSet = Handle(303u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);

	ASSERT_EQ(sys.GetOpaqueStream()->GetMdiBuckets().size(), 1u);
	ASSERT_EQ(sys.GetWaterReflectionStream()->GetMdiBuckets().size(), 1u);
	ASSERT_EQ(sys.GetWaterRefractionStream()->GetMdiBuckets().size(), 1u);
	EXPECT_EQ(sys.GetOpaqueStream()->GetMdiBuckets()[0].globalDescriptorSet, ctx.globalDescriptorSet);
	EXPECT_EQ(sys.GetWaterReflectionStream()->GetMdiBuckets()[0].globalDescriptorSet, ctx.reflectionGlobalDescriptorSet);
	EXPECT_EQ(sys.GetWaterRefractionStream()->GetMdiBuckets()[0].globalDescriptorSet, ctx.refractionGlobalDescriptorSet);

	auto checkViewPackets = [&](DrawStream* stream, const Handle expectedSet0, const Handle expectedInstSet2) {
		uint32_t instCount = 0u;
		uint32_t directIndirectCount = 0u;
		const auto view = stream->Build();
		for (const DrawPacket& p : view)
		{
			EXPECT_EQ(p.descriptorSets[0], expectedSet0);
			EXPECT_NE(p.indirectCommandIndex, UINT32_MAX);
			if (p.useInstancedIndirectBuffer)
			{
				EXPECT_EQ(p.descriptorSets[2], expectedInstSet2);
				++instCount;
			}
			else
			{
				EXPECT_EQ(p.descriptorSets[2], ctx.pointLightDescriptorSet);
				EXPECT_EQ(p.descriptorSets[3], ctx.forwardIblDescriptorSet);
				++directIndirectCount;
			}
		}
		EXPECT_EQ(instCount, 1u);
		EXPECT_EQ(directIndirectCount, 1u);
	};

	checkViewPackets(sys.GetOpaqueStream(), ctx.globalDescriptorSet, ctx.gpuInstanceDescriptorSet);
	checkViewPackets(sys.GetWaterReflectionStream(), ctx.reflectionGlobalDescriptorSet, ctx.reflectionGpuInstanceDescriptorSet);
	checkViewPackets(sys.GetWaterRefractionStream(), ctx.refractionGlobalDescriptorSet, ctx.refractionGpuInstanceDescriptorSet);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, ParallelOverflowWithWaterViewsMatchesSequentialColdAndWarm)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "GBuffer::Standard";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);

	constexpr uint32_t	kExtra = 16u;
	RenderFrameSnapshot snapshot{};
	snapshot.renderables.reserve(MAX_GPU_CULL_OBJECTS + kExtra);
	for (uint32_t i = 0u; i < MAX_GPU_CULL_OBJECTS + kExtra; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = matId;
		// Put half of the overflow items far outside the frustum.
		const bool isOutside = (i >= MAX_GPU_CULL_OBJECTS) && ((i % 2u) == 1u);
		const float x = isOutside ? 500.0f : 0.0f;
		item.worldMatrix = Matrix4::Identity.Translate(x, 0.0f, -5.0f);
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	JobSystem	 parJobs(4u);
	RenderSystem seqSys(&rm, nullptr);
	RenderSystem parSys(&rm, &parJobs);

	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
	ctx.reflectionViewProj = ctx.mainViewProj;
	ctx.reflectionEnabled = true;
	ctx.refractionEnabled = true;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGlobalDescriptorSet = Handle(101u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGlobalDescriptorSet = Handle(102u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	// Both cold and warm frames must match identically across all 3 views.
	for (int frame = 0; frame < 2; ++frame)
	{
		seqSys.BuildDrawStreams(snapshot, ctx);
		parSys.BuildDrawStreams(snapshot, ctx);
		seqSys.CommitFrameHistory(snapshot);
		parSys.CommitFrameHistory(snapshot);

		// Only the 8 in-frustum overflow items should be emitted on main, reflection, and refraction.
		EXPECT_EQ(seqSys.GetOpaqueStream()->Size(), kExtra / 2u);
		EXPECT_EQ(parSys.GetOpaqueStream()->Size(), kExtra / 2u);
		EXPECT_EQ(seqSys.GetWaterReflectionStream()->Size(), kExtra / 2u);
		EXPECT_EQ(parSys.GetWaterReflectionStream()->Size(), kExtra / 2u);
		EXPECT_EQ(seqSys.GetWaterRefractionStream()->Size(), kExtra / 2u);
		EXPECT_EQ(parSys.GetWaterRefractionStream()->Size(), kExtra / 2u);
	}

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, GrassChunkOverflowUsesGrassPipelineInWarmFrames)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	PipelineResourceCache opaquePipe{};
	opaquePipe.name = "GBuffer::Opaque";
	opaquePipe.layoutName = "GBuffer::Standard";
	opaquePipe.pipeline = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	opaquePipe.pipelineLayout = Handle(1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(opaquePipe);

	PipelineResourceCache grassPipe{};
	grassPipe.name = "GBuffer::Grass";
	grassPipe.layoutName = "GBuffer::Grass";
	grassPipe.pipeline = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	grassPipe.pipelineLayout = Handle(2u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(grassPipe);

	constexpr uint32_t	kGrassExtra = 4u;
	RenderFrameSnapshot snapshot{};
	snapshot.renderables.reserve(MAX_GPU_CULL_OBJECTS + kGrassExtra);
	for (uint32_t i = 0u; i < MAX_GPU_CULL_OBJECTS + kGrassExtra; ++i)
	{
		RenderableSnapshot item{};
		item.entityId = i + 1u;
		item.meshId = meshId;
		item.materialId = (i < MAX_GPU_CULL_OBJECTS) ? matId : InvalidResourceId;
		item.flags = (i < MAX_GPU_CULL_OBJECTS) ? RenderableFlags::None : RenderableFlags::GrassChunk;
		item.worldMatrix = Matrix4::Identity.Translate(0.0f, 0.0f, -5.0f);
		item.prevWorldMatrix = item.worldMatrix;
		snapshot.renderables.push_back(item);
	}

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	const bool prevGrass = settings.enableProceduralGrass;
	settings.enableGPUCulling = true;
	settings.enableProceduralGrass = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Perspective(60.0f, 1.0f, 0.1f, 100.0f);
	ctx.reflectionViewProj = ctx.mainViewProj;
	ctx.reflectionEnabled = true;
	ctx.refractionEnabled = true;
	ctx.grassEnabled = true;
	ctx.gpuGrassActive = false;
	ctx.gpuCullActive = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.reflectionGlobalDescriptorSet = Handle(101u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.refractionGlobalDescriptorSet = Handle(102u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	// Cold frame + warm frame: overflow grass chunks must use grassPipe and setCount == 1.
	for (int frame = 0; frame < 2; ++frame)
	{
		sys.BuildDrawStreams(snapshot, ctx);
		sys.CommitFrameHistory(snapshot);

		auto verifyGrassOnly = [&](DrawStream* stream, const Handle expectedSet0) {
			uint32_t grassCount = 0u;
			for (const DrawPacket& p : stream->Build())
			{
				if (p.pipeline == grassPipe.pipeline)
				{
					EXPECT_EQ(p.descriptorSetCount, 1u);
					EXPECT_EQ(p.descriptorSets[0], expectedSet0);
					++grassCount;
				}
			}
			EXPECT_EQ(grassCount, kGrassExtra);
		};
		verifyGrassOnly(sys.GetOpaqueStream(), ctx.globalDescriptorSet);
		verifyGrassOnly(sys.GetWaterReflectionStream(), ctx.reflectionGlobalDescriptorSet);
		verifyGrassOnly(sys.GetWaterRefractionStream(), ctx.refractionGlobalDescriptorSet);
	}

	settings.enableGPUCulling = prevGpuCull;
	settings.enableProceduralGrass = prevGrass;
}

TEST(RenderSystemParallelTest, LateResourceRegistrationInvalidatesOpaqueSceneCache)
{
	ResourceManager rm(nullptr);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	PipelineResourceCache opaquePipe{};
	opaquePipe.name = "GBuffer::Opaque";
	opaquePipe.layoutName = "GBuffer::Standard";
	opaquePipe.pipeline = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	opaquePipe.pipelineLayout = Handle(1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	rm.RegisterPipelineCacheForTest(opaquePipe);

	// Register mesh 1 so we know the next ResourceId will be valid once registered,
	// or start with a missing meshId that becomes valid after RegisterMeshCacheForTest.
	const ResourceId futureMeshId = static_cast<ResourceId>(rm.GetResourceGeneration() + 1u);

	RenderFrameSnapshot snapshot{};
	RenderableSnapshot	item{};
	item.entityId = 1u;
	item.meshId = futureMeshId;
	item.materialId = matId;
	item.worldMatrix = Matrix4::Identity;
	item.prevWorldMatrix = Matrix4::Identity;
	snapshot.renderables.push_back(item);

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.gpuCullActive = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	// Frame 1: mesh not registered yet -> 0 GPU objects.
	sys.BuildDrawStreams(snapshot, ctx);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_TRUE(sys.GetGpuObjects().empty());

	// Register the mesh now -> resource generation bumps -> cache must rebuild.
	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId actualMeshId = rm.RegisterMeshCacheForTest(mesh);
	snapshot.renderables[0].meshId = actualMeshId;

	sys.BuildDrawStreams(snapshot, ctx);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 2u);
	EXPECT_EQ(sys.GetGpuObjects().size(), 1u);

	settings.enableGPUCulling = prevGpuCull;
}

TEST(RenderSystemParallelTest, OpaqueSceneCacheHandlesConfigTogglesResetAndTeleport)
{
	ResourceManager rm(nullptr);

	MeshResourceCache mesh{};
	mesh.vertexBuffer = Handle(1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.indexBuffer = Handle(2u, 1u, static_cast<uint8_t>(HandleType::Buffer));
	mesh.vertexCount = 3u;
	mesh.indexCount = 3u;
	mesh.boundsMin = Vector3(-0.5f);
	mesh.boundsMax = Vector3(0.5f);
	const ResourceId meshId = rm.RegisterMeshCacheForTest(mesh);

	MaterialResourceCache mat{};
	mat.pipelineName = "GBuffer::Opaque";
	mat.alphaMode = EAlphaMode::Opaque;
	mat.descriptorSetHandle = Handle(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	mat.bindlessIndex = 0u;
	const ResourceId matId = rm.RegisterMaterialCacheForTest(mat);

	auto regPipe = [&](const char* name, const uint32_t id) {
		PipelineResourceCache p{};
		p.name = name;
		p.layoutName = "GBuffer::Standard";
		p.pipeline = Handle(id, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		p.pipelineLayout = Handle(id, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		rm.RegisterPipelineCacheForTest(p);
	};
	regPipe("GBuffer::Opaque", 1u);
	regPipe("GBuffer::OpaqueMDI", 2u);

	RenderFrameSnapshot snapshot{};
	RenderableSnapshot	item{};
	item.entityId = 1u;
	item.meshId = meshId;
	item.materialId = matId;
	item.worldMatrix = Matrix4::Identity;
	item.prevWorldMatrix = Matrix4::Identity;
	snapshot.renderables.push_back(item);

	auto&	   settings = RenderSettings::Get();
	const bool prevGpuCull = settings.enableGPUCulling;
	settings.enableGPUCulling = true;

	RenderSystem	  sys(&rm, nullptr);
	RenderViewContext ctx{};
	ctx.mainViewProj = Matrix4::Identity;
	ctx.gpuCullActive = true;
	ctx.useMultiDrawIndirect = true;
	ctx.globalDescriptorSet = Handle(100u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	ctx.bindlessSceneDescriptorSet = Handle(200u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 1u);
	EXPECT_EQ(sys.GetMdiBucketCount(), 1u);
	(void)sys.ConsumeGpuObjectsDirty();
	(void)sys.ConsumeMdiObjectsDirty();

	// Toggle MDI off -> configSig changes -> rebuilds cleanly.
	ctx.useMultiDrawIndirect = false;
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 2u);
	EXPECT_EQ(sys.GetMdiBucketCount(), 0u);

	// Toggle MDI back on -> rebuilds cleanly.
	ctx.useMultiDrawIndirect = true;
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 3u);
	EXPECT_EQ(sys.GetMdiBucketCount(), 1u);
	(void)sys.ConsumeGpuObjectsDirty();
	(void)sys.ConsumeMdiObjectsDirty();

	// Teleport in warm path -> updates transform in place with prevModel == model (no motion smear).
	snapshot.renderables[0].worldMatrix = Matrix4::Identity.Translate(50.0f, 0.0f, 0.0f);
	snapshot.renderables[0].prevWorldMatrix = snapshot.renderables[0].worldMatrix;
	snapshot.renderables[0].teleportGeneration = 1u;
	sys.BuildDrawStreams(snapshot, ctx);
	sys.CommitFrameHistory(snapshot);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 3u);
	EXPECT_TRUE(sys.ConsumeGpuObjectsDirty());
	EXPECT_TRUE(sys.ConsumeMdiObjectsDirty());
	EXPECT_FLOAT_EQ(sys.GetMdiObjects()[0].model.GetTranslation().GetX(), 50.0f);
	EXPECT_FLOAT_EQ(sys.GetMdiObjects()[0].prevModel.GetTranslation().GetX(), 50.0f);

	// ResetFrameHistory invalidates the cache -> next build rebuilds cleanly.
	sys.ResetFrameHistory();
	sys.BuildDrawStreams(snapshot, ctx);
	EXPECT_EQ(sys.GetOpaqueSceneRebuildCount(), 4u);

	settings.enableGPUCulling = prevGpuCull;
}

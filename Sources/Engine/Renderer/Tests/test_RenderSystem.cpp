#include <Common/RenderSettings.hpp>
#include <Renderer/System/RenderSystem.hpp>
#include <ResourceManager/ResourceManager.hpp>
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

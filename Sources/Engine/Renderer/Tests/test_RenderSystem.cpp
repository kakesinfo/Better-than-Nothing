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
		RenderSystem	 m_renderSystem{&m_resourceManager};
		Scene			 m_scene{nullptr};

		SceneObject AddMeshEntity(const ResourceId meshId)
		{
			SceneObject obj = m_scene.CreateObject("mesh");
			auto&		  meshComp = obj.AddComponent<MeshComponent>();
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

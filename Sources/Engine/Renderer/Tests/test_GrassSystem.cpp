#include <Data/Graphics/GlobalUniformData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <Renderer/System/GrassSystem.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(GrassSystemTest, CollectsChunkCountAndAppliesUniformsFromSnapshot)
{
	GrassSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableProceduralGrass = true;
	snapshot.settings.grassWindStrength = 1.75f;
	snapshot.settings.grassWindSpeed = 2.25f;
	snapshot.settings.grassFadeDistance = 120.0f;

	RenderableSnapshot validGrass{};
	validGrass.meshId = 10u;
	validGrass.flags = RenderableFlags::GrassChunk;
	snapshot.renderables.push_back(validGrass);
	snapshot.renderables.push_back(validGrass);

	RenderableSnapshot invalidGrass{};
	invalidGrass.meshId = InvalidResourceId;
	invalidGrass.flags = RenderableFlags::GrassChunk;
	snapshot.renderables.push_back(invalidGrass);

	RenderableSnapshot nonGrass{};
	nonGrass.meshId = 11u;
	nonGrass.flags = RenderableFlags::TerrainChunk;
	snapshot.renderables.push_back(nonGrass);

	const GrassFrameData& frame = system.Update(snapshot);
	EXPECT_TRUE(frame.enabled);
	EXPECT_EQ(frame.chunkCount, 2u);
	EXPECT_FLOAT_EQ(frame.windStrength, 1.75f);
	EXPECT_FLOAT_EQ(frame.windSpeed, 2.25f);
	EXPECT_FLOAT_EQ(frame.fadeDistance, 120.0f);

	GlobalUniformData uniforms{};
	system.ApplyToGlobalUniforms(uniforms);
	EXPECT_FLOAT_EQ(uniforms.grassWindStrength, 1.75f);
	EXPECT_FLOAT_EQ(uniforms.grassWindSpeed, 2.25f);
	EXPECT_FLOAT_EQ(uniforms.grassFadeDistance, 120.0f);
}

TEST(GrassSystemTest, DisabledGrassReportsZeroChunks)
{
	GrassSystem			system;
	RenderFrameSnapshot snapshot{};
	snapshot.settings.enableProceduralGrass = false;

	RenderableSnapshot grass{};
	grass.meshId = 10u;
	grass.flags = RenderableFlags::GrassChunk;
	snapshot.renderables.push_back(grass);

	const GrassFrameData& frame = system.Update(snapshot);
	EXPECT_FALSE(frame.enabled);
	EXPECT_EQ(frame.chunkCount, 0u);
}

TEST(GrassSystemTest, UpdatesFromSceneDirectly)
{
	Scene scene(nullptr);

	SceneObject grass1 = scene.CreateObject("grass1");
	grass1.AddComponent<GrassChunkComponent>();
	grass1.AddComponent<MeshComponent>().meshId = 1u;

	SceneObject grass2 = scene.CreateObject("grass2");
	grass2.AddComponent<GrassChunkComponent>();
	grass2.AddComponent<MeshComponent>().meshId = InvalidResourceId;

	RenderSettingsData settings{};
	settings.enableProceduralGrass = true;
	settings.grassWindStrength = 0.5f;

	GrassSystem			  system;
	const GrassFrameData& frame = system.Update(scene, settings);
	EXPECT_TRUE(frame.enabled);
	EXPECT_EQ(frame.chunkCount, 1u);
	EXPECT_FLOAT_EQ(frame.windStrength, 0.5f);
}

#include <Common/RenderSettings.hpp>
#include <Math/Quaternion.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>
#include <Renderer/System/LightSystem.hpp>
#include <Renderer/System/RenderSystem.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <gtest/gtest.h>

#include <cmath>

using namespace BetterThanNothing;

TEST(RenderFrameSnapshotTest, ExtractsCameraLightsAndRenderablesAndReusesCapacity)
{
	Scene scene(nullptr);

	SceneObject cam = scene.InitCamera(60.0f, 0.2f, 500.0f);
	cam.GetTransform().SetPosition(Vector3(1.0f, 2.0f, 3.0f));

	DirectionalLightData dir{};
	dir.revDirection = Vector3(0.0f, 1.0f, 0.0f);
	dir.color = Vector3(1.0f, 0.9f, 0.8f);
	dir.illuminanceLux = 90000.0f;
	scene.SetDirectionalLight(dir);

	LightData pt{};
	pt.position = Vector3(0.0f, 0.0f, -10.0f);
	pt.radius = 8.0f;
	pt.luminousPowerLm = 5000.0f;
	scene.AddPointLight(pt);

	SceneObject spot = scene.CreateObject("Spot");
	spot.GetTransform().SetPosition(Vector3(0.0f, 0.0f, -12.0f));
	spot.GetTransform().SetRotation(Quaternion::AngleAxis(90.0f, Vector3::Up));
	auto& spotComp = spot.AddComponent<SpotLightComponent>();
	spotComp.innerConeAngle = 0.2f;
	spotComp.outerConeAngle = 0.4f;

	SceneObject terrain = scene.CreateObject("TerrainChunk");
	terrain.AddComponent<MeshComponent>().meshId = 10u;
	terrain.AddComponent<TerrainChunkComponent>();

	SceneObject grass = scene.CreateObject("GrassChunk");
	grass.AddComponent<MeshComponent>().meshId = 11u;
	grass.AddComponent<GrassChunkComponent>();

	SceneObject water = scene.CreateObject("WaterChunk");
	water.AddComponent<MeshComponent>().meshId = 12u;
	water.AddComponent<WaterChunkComponent>();

	SceneObject invalid = scene.CreateObject("Invalid");
	invalid.AddComponent<MeshComponent>().meshId = InvalidResourceId;

	TransformSystem::UpdateTransforms(scene.GetRegistry());
	CameraSystem::UpdateCameras(scene.GetRegistry());

	RenderFrameSnapshot snapshot;
	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 0.016f, 7u, snapshot);

	EXPECT_EQ(snapshot.frameNumber, 7u);
	EXPECT_TRUE(snapshot.camera.valid);
	EXPECT_FLOAT_EQ(snapshot.camera.fov, 60.0f);
	EXPECT_FLOAT_EQ(snapshot.camera.worldPosition.GetX(), 1.0f);
	EXPECT_FLOAT_EQ(snapshot.directionalLight.illuminanceLux, 90000.0f);
	ASSERT_EQ(snapshot.pointLights.size(), 1u);
	ASSERT_EQ(snapshot.spotLights.size(), 1u);
	EXPECT_NEAR(snapshot.spotLights[0].direction.GetX(), -1.0f, 1e-5f);
	EXPECT_FLOAT_EQ(snapshot.spotLights[0].cosInnerCone, std::cos(0.2f));
	EXPECT_EQ(snapshot.renderables.size(), 3u);

	const size_t capBefore = snapshot.renderables.capacity();
	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 0.016f, 8u, snapshot);
	EXPECT_EQ(snapshot.frameNumber, 8u);
	EXPECT_EQ(snapshot.renderables.capacity(), capBefore);
}

TEST(RenderFrameSnapshotTest, LightSystemSnapshotMatchesSceneOverload)
{
	Scene scene(nullptr);
	scene.InitCamera(90.0f, 0.1f, 100.0f);

	LightData pt{};
	pt.position = Vector3(0.0f, 0.0f, -10.0f);
	pt.radius = 5.0f;
	pt.luminousPowerLm = 1000.0f;
	scene.AddPointLight(pt);

	TransformSystem::UpdateTransforms(scene.GetRegistry());
	CameraSystem::UpdateCameras(scene.GetRegistry());

	const Matrix4 viewProj = Matrix4::Perspective(90.0f, 1.0f, 0.1f, 100.0f) * Matrix4::Identity;

	RenderFrameSnapshot snapshot;
	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 0.016f, 1u, snapshot);

	LightSystem			  sceneLights;
	LightSystem			  snapshotLights;
	const LightFrameData& a = sceneLights.Update(scene, viewProj, Vector3::Zero);
	const LightFrameData& b = snapshotLights.Update(snapshot, viewProj, Vector3::Zero);

	ASSERT_EQ(a.Count(), b.Count());
	ASSERT_EQ(a.Count(), 1u);
	EXPECT_FLOAT_EQ(a.lights[0].position.GetZ(), b.lights[0].position.GetZ());
	EXPECT_FLOAT_EQ(a.lights[0].luminousPowerLm, b.lights[0].luminousPowerLm);
}

TEST(RenderFrameSnapshotTest, RenderSystemSnapshotCollectsTlasConsistently)
{
	ResourceManager		resourceManager(nullptr);
	RenderSystem		renderSystem(&resourceManager);
	RenderFrameSnapshot snapshot;

	RenderableSnapshot grass{};
	grass.meshId = 1u;
	grass.flags = RenderableFlags::GrassChunk;
	snapshot.renderables.push_back(grass);

	RenderableSnapshot water{};
	water.meshId = 2u;
	water.flags = RenderableFlags::WaterChunk;
	snapshot.renderables.push_back(water);

	renderSystem.CollectTlasInstances(snapshot);
	EXPECT_TRUE(renderSystem.GetTlasInstances().empty());
}

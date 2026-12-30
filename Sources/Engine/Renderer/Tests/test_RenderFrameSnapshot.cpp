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

TEST(RenderFrameSnapshotTest, CameraSnapshotInterpolatesPositionAndRotation)
{
	CameraSnapshot cam{};
	cam.valid = true;
	cam.prevWorldPosition = Vector3(0.0f, 0.0f, 0.0f);
	cam.worldPosition = Vector3(10.0f, 4.0f, -2.0f);
	cam.prevWorldRotation = Quaternion::AngleAxis(0.0f, Vector3::Up);
	cam.worldRotation = Quaternion::AngleAxis(90.0f, Vector3::Up);
	cam.prevViewMatrix = Matrix4(cam.prevWorldRotation.Conjugated()) * Matrix4::Identity.Translate(-cam.prevWorldPosition);
	cam.viewMatrix = Matrix4(cam.worldRotation.Conjugated()) * Matrix4::Identity.Translate(-cam.worldPosition);

	const auto at0 = cam.ComputeInterpolated(0.0f);
	EXPECT_FLOAT_EQ(at0.worldPosition.GetX(), 0.0f);
	EXPECT_EQ(at0.viewMatrix, cam.prevViewMatrix);

	const auto at1 = cam.ComputeInterpolated(1.0f);
	EXPECT_FLOAT_EQ(at1.worldPosition.GetX(), 10.0f);
	EXPECT_EQ(at1.viewMatrix, cam.viewMatrix);

	const auto atMid = cam.ComputeInterpolated(0.5f);
	EXPECT_NEAR(atMid.worldPosition.GetX(), 5.0f, 1e-4f);
	EXPECT_NEAR(atMid.worldPosition.GetY(), 2.0f, 1e-4f);
	EXPECT_NEAR(atMid.worldPosition.GetZ(), -1.0f, 1e-4f);
	const Matrix4 expectedMidView =
		Matrix4(Quaternion::AngleAxis(45.0f, Vector3::Up).Conjugated()) * Matrix4::Identity.Translate(-atMid.worldPosition);
	EXPECT_NEAR(atMid.viewMatrix.GetTranslation().GetX(), expectedMidView.GetTranslation().GetX(), 1e-4f);
	EXPECT_NEAR(atMid.viewMatrix.GetTranslation().GetZ(), expectedMidView.GetTranslation().GetZ(), 1e-4f);
}

TEST(RenderFrameSnapshotTest, LightSystemInterpolatesPointAndSpotLights)
{
	RenderFrameSnapshot snapshot;
	snapshot.interpolationAlpha = 0.5f;

	PointLightSnapshot pt{};
	pt.entityId = 1u;
	pt.prevPosition = Vector3(0.0f, 0.0f, -10.0f);
	pt.position = Vector3(4.0f, 0.0f, -10.0f);
	pt.radius = 10.0f;
	pt.luminousPowerLm = 1000.0f;
	snapshot.pointLights.push_back(pt);

	SpotLightSnapshot spot{};
	spot.entityId = 2u;
	spot.prevPosition = Vector3(0.0f, 2.0f, -10.0f);
	spot.position = Vector3(0.0f, 6.0f, -10.0f);
	spot.prevDirection = Vector3(0.0f, 0.0f, -1.0f);
	spot.direction = Vector3(1.0f, 0.0f, 0.0f);
	spot.radius = 10.0f;
	spot.luminousPowerLm = 1000.0f;
	snapshot.spotLights.push_back(spot);

	const Matrix4 viewProj = Matrix4::Perspective(90.0f, 1.0f, 0.1f, 100.0f) * Matrix4::Identity;
	LightSystem	  lights;
	const auto&	  frame = lights.Update(snapshot, viewProj, Vector3::Zero);

	ASSERT_EQ(frame.Count(), 2u);
	EXPECT_NEAR(frame.lights[0].position.GetX(), 2.0f, 1e-4f);
	EXPECT_NEAR(frame.lights[1].position.GetY(), 4.0f, 1e-4f);
	EXPECT_NEAR(frame.lights[1].direction.GetX(), std::sqrt(0.5f), 1e-4f);
	EXPECT_NEAR(frame.lights[1].direction.GetZ(), -std::sqrt(0.5f), 1e-4f);
}

TEST(RenderFrameSnapshotTest, RenderSystemTracksPreviousRenderHistoryAcrossMultiStepAndTeleport)
{
	ResourceManager		resourceManager(nullptr);
	RenderSystem		renderSystem(&resourceManager);
	RenderFrameSnapshot snapshot;

	RenderableSnapshot obj{};
	obj.entityId = 42u;
	obj.teleportGeneration = 0u;
	obj.meshId = 1u;
	obj.prevWorldMatrix = Matrix4::Identity.Translate(0.0f, 0.0f, 0.0f);
	obj.worldMatrix = Matrix4::Identity.Translate(2.0f, 0.0f, 0.0f);
	snapshot.renderables.push_back(obj);
	snapshot.interpolationAlpha = 0.5f;

	// First frame: no prior render history -> prevRenderWorld == currentRenderWorld (zero motion).
	const Matrix4 firstRenderWorld = Matrix4::InterpolateTRS(obj.prevWorldMatrix, obj.worldMatrix, 0.5f);
	EXPECT_NEAR(renderSystem.ResolvePrevRenderWorldMatrix(obj, firstRenderWorld).GetTranslation().GetX(), 1.0f, 1e-4f);

	renderSystem.CommitFrameHistory(snapshot);

	// Second frame after 2 fixed simulation steps (sim moved 2 -> 6, prevSim=4, currSim=6, alpha=0.5 -> renderWorld=5).
	// Motion vector MUST use previous RENDER world (1.0), NOT previous SIM world (4.0).
	snapshot.renderables[0].prevWorldMatrix = Matrix4::Identity.Translate(4.0f, 0.0f, 0.0f);
	snapshot.renderables[0].worldMatrix = Matrix4::Identity.Translate(6.0f, 0.0f, 0.0f);
	const Matrix4 secondRenderWorld = Matrix4::InterpolateTRS(snapshot.renderables[0].prevWorldMatrix, snapshot.renderables[0].worldMatrix, 0.5f);
	EXPECT_NEAR(renderSystem.ResolvePrevRenderWorldMatrix(snapshot.renderables[0], secondRenderWorld).GetTranslation().GetX(), 1.0f, 1e-4f);

	renderSystem.CommitFrameHistory(snapshot);

	// Teleport: generation incremented -> zero motion vector (prevRenderWorld == currentRenderWorld).
	snapshot.renderables[0].teleportGeneration = 1u;
	snapshot.renderables[0].prevWorldMatrix = Matrix4::Identity.Translate(100.0f, 0.0f, 0.0f);
	snapshot.renderables[0].worldMatrix = Matrix4::Identity.Translate(100.0f, 0.0f, 0.0f);
	EXPECT_NEAR(renderSystem.ResolvePrevRenderWorldMatrix(snapshot.renderables[0], snapshot.renderables[0].worldMatrix).GetTranslation().GetX(), 100.0f, 1e-4f);
}

TEST(RenderFrameSnapshotTest, EndToEndTeleportPreventsInterpolationSlideAndGhosting)
{
	Scene		 scene(nullptr);
	SceneObject obj = scene.CreateObject("Teleportable");
	obj.AddComponent<MeshComponent>().meshId = 1u;
	obj.GetTransform().SetPosition(Vector3(0.0f, 0.0f, 0.0f));
	TransformSystem::UpdateTransforms(scene.GetRegistry());

	RenderFrameSnapshot snapshot;
	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 1.0f / 60.0f, 0u, snapshot, 0.5f);
	ASSERT_EQ(snapshot.renderables.size(), 1u);

	ResourceManager resourceManager(nullptr);
	RenderSystem	renderSystem(&resourceManager);
	renderSystem.CommitFrameHistory(snapshot);

	// Simulate editor position teleport: SetPosition + ResetInterpolationHistory.
	obj.GetTransform().SetPosition(Vector3(50.0f, 0.0f, 0.0f));
	obj.GetTransform().ResetInterpolationHistory();
	TransformSystem::UpdateTransforms(scene.GetRegistry());

	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 1.0f / 60.0f, 1u, snapshot, 0.5f);
	ASSERT_EQ(snapshot.renderables.size(), 1u);
	EXPECT_EQ(snapshot.renderables[0].teleportGeneration, 1u);

	const Matrix4 interpWorld = Matrix4::InterpolateTRS(snapshot.renderables[0].prevWorldMatrix, snapshot.renderables[0].worldMatrix, snapshot.interpolationAlpha);
	EXPECT_NEAR(interpWorld.GetTranslation().GetX(), 50.0f, 1e-4f);
	EXPECT_NEAR(renderSystem.ResolvePrevRenderWorldMatrix(snapshot.renderables[0], interpWorld).GetTranslation().GetX(), 50.0f, 1e-4f);
}

TEST(RenderFrameSnapshotTest, DirectionalLightInterpolatesAndResetsHistory)
{
	Scene				scene(nullptr);
	DirectionalLightData dir{};
	dir.revDirection = Vector3(0.0f, -1.0f, 0.0f);
	dir.color = Vector3::One;
	dir.illuminanceLux = 100000.0f;
	scene.SetDirectionalLight(dir);

	// Next fixed simulation step rotates the sun.
	DirectionalLightComponent::BeginSimulationStep(scene.GetRegistry());
	auto view = scene.GetView<DirectionalLightComponent>();
	auto& light = view.get<DirectionalLightComponent>(*view.begin());
	light.direction = Vector3(1.0f, 0.0f, 0.0f);

	RenderFrameSnapshot snapshot;
	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 1.0f / 60.0f, 1u, snapshot, 0.5f);

	const Vector3 at0 = snapshot.directionalLight.GetInterpolatedDirection(0.0f);
	const Vector3 atMid = snapshot.directionalLight.GetInterpolatedDirection(0.5f);
	const Vector3 at1 = snapshot.directionalLight.GetInterpolatedDirection(1.0f);
	EXPECT_NEAR(at0.GetY(), -1.0f, 1e-4f);
	EXPECT_NEAR(atMid.GetX(), std::sqrt(0.5f), 1e-4f);
	EXPECT_NEAR(atMid.GetY(), -std::sqrt(0.5f), 1e-4f);
	EXPECT_NEAR(at1.GetX(), 1.0f, 1e-4f);

	// Resetting interpolation history snaps prevDirection to direction.
	light.ResetInterpolationHistory();
	ExtractRenderFrameSnapshot(scene, RenderSettings::Get(), 1.0f / 60.0f, 2u, snapshot, 0.5f);
	const Vector3 afterReset = snapshot.directionalLight.GetInterpolatedDirection(0.0f);
	EXPECT_NEAR(afterReset.GetX(), 1.0f, 1e-4f);
	EXPECT_NEAR(afterReset.GetY(), 0.0f, 1e-4f);
}

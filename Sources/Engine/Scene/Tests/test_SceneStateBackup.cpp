/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/SceneStateBackup.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(SceneStateBackup, RestoresMutableComponentsAndDestroysSpawnedEntities)
{
	Scene scene(nullptr);

	SceneObject cam = scene.InitCamera(60.0f, 0.2f, 500.0f);
	cam.GetTransform().SetPosition(1.0f, 2.0f, 3.0f);
	cam.GetComponent<CameraComponent>().SetPhysicalExposure(8.0f, 1.0f / 250.0f, 200.0f, 0.5f);
	auto& controller = cam.AddComponent<CameraControllerComponent>();
	controller.moveSpeed = 18.0f;
	controller.rotateSpeed = 0.2f;
	controller.SetYawPitch(cam.GetTransform(), 30.0f, -15.0f);

	SceneObject prop = scene.CreateObject("Prop");
	prop.GetTransform().SetPosition(4.0f, 5.0f, 6.0f);
	prop.GetTransform().SetEulerDegrees(Vector3(10.0f, 20.0f, 30.0f));
	prop.GetTransform().SetScale(Vector3(2.0f, 3.0f, 4.0f));
	const Quaternion initialPropRot = prop.GetTransform().rotation;

	DirectionalLightData dirData{};
	dirData.revDirection = Vector3(0.0f, -1.0f, 0.0f);
	dirData.color = Vector3(1.0f, 0.9f, 0.8f);
	dirData.illuminanceLux = 90000.0f;
	SceneObject dirLight = scene.SetDirectionalLight(dirData);

	LightData ptData{};
	ptData.position = Vector3(7.0f, 8.0f, 9.0f);
	ptData.color = Vector3(0.2f, 0.4f, 0.8f);
	ptData.luminousPowerLm = 12345.0f;
	ptData.radius = 15.0f;
	SceneObject pointLight = scene.AddPointLight(ptData, "BlueLamp");

	SceneObject spotLight = scene.CreateObject("Spot");
	auto&		spotComp = spotLight.AddComponent<SpotLightComponent>();
	spotComp.color = Vector3(1.0f, 0.5f, 0.25f);
	spotComp.luminousPowerLm = 5000.0f;
	spotComp.radius = 12.0f;
	spotComp.innerConeAngle = 0.2f;
	spotComp.outerConeAngle = 0.6f;

	SceneObject windObj = scene.CreateObject("WindSystem");
	auto&		windComp = windObj.AddComponent<WindComponent>();
	windComp.baseSpeed = 6.5f;
	windComp.windTime = 12.0f;
	windComp.azimuthDegrees = 45.0f;

	TransformSystem::UpdateTransforms(scene.GetRegistry());
	CameraSystem::UpdateCameras(scene.GetRegistry());

	SceneStateBackup backup;
	backup.Capture(scene);
	ASSERT_TRUE(backup.HasBackup());

	// Mutate everything and spawn a temporary entity (simulating Play mode).
	cam.GetTransform().SetPosition(99.0f, 99.0f, 99.0f);
	cam.GetComponent<CameraComponent>().SetPhysicalExposure(2.8f, 1.0f / 60.0f, 800.0f, -2.0f);
	cam.GetComponent<CameraControllerComponent>().SetYawPitch(cam.GetTransform(), -120.0f, 45.0f);

	prop.GetTransform().SetPosition(-10.0f, -20.0f, -30.0f);
	prop.GetTransform().Rotate(90.0f, Vector3::Up);
	prop.GetTransform().SetScale(0.5f);

	dirLight.GetComponent<DirectionalLightComponent>().illuminanceLux = 100.0f;
	dirLight.GetComponent<DirectionalLightComponent>().color = Vector3(0.1f, 0.1f, 0.1f);

	pointLight.GetComponent<PointLightComponent>().luminousPowerLm = 42.0f;
	pointLight.GetComponent<PointLightComponent>().radius = 1.0f;

	spotLight.GetComponent<SpotLightComponent>().outerConeAngle = 1.2f;
	windObj.GetComponent<WindComponent>().baseSpeed = 30.0f;
	windObj.GetComponent<WindComponent>().windTime = 999.0f;

	SceneObject spawned = scene.CreateObject("PlaySpawned");
	const entt::entity spawnedId = spawned.GetEntity();
	EXPECT_TRUE(scene.GetRegistry().valid(spawnedId));

	// Restore and verify.
	backup.Restore(scene);

	EXPECT_FALSE(scene.GetRegistry().valid(spawnedId));

	EXPECT_NEAR(cam.GetTransform().position.GetX(), 1.0f, 1e-4f);
	EXPECT_NEAR(cam.GetTransform().position.GetY(), 2.0f, 1e-4f);
	EXPECT_NEAR(cam.GetTransform().position.GetZ(), 3.0f, 1e-4f);
	EXPECT_NEAR(cam.GetComponent<CameraComponent>().aperture, 8.0f, 1e-4f);
	EXPECT_NEAR(cam.GetComponent<CameraComponent>().iso, 200.0f, 1e-4f);
	EXPECT_NEAR(cam.GetComponent<CameraControllerComponent>().yaw, 30.0f, 1e-4f);
	EXPECT_NEAR(cam.GetComponent<CameraControllerComponent>().pitch, -15.0f, 1e-4f);

	EXPECT_NEAR(prop.GetTransform().position.GetX(), 4.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().position.GetY(), 5.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().position.GetZ(), 6.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().scale.GetX(), 2.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().scale.GetY(), 3.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().scale.GetZ(), 4.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().rotation.GetW(), initialPropRot.GetW(), 1e-4f);
	EXPECT_NEAR(prop.GetTransform().rotation.GetX(), initialPropRot.GetX(), 1e-4f);
	EXPECT_NEAR(prop.GetTransform().rotation.GetY(), initialPropRot.GetY(), 1e-4f);
	EXPECT_NEAR(prop.GetTransform().rotation.GetZ(), initialPropRot.GetZ(), 1e-4f);

	// prevWorldMatrix == worldMatrix after restore (no interpolation jump).
	EXPECT_EQ(prop.GetTransform().prevWorldMatrix, prop.GetTransform().worldMatrix);
	EXPECT_EQ(cam.GetComponent<CameraComponent>().prevViewMatrix, cam.GetComponent<CameraComponent>().viewMatrix);

	EXPECT_NEAR(dirLight.GetComponent<DirectionalLightComponent>().illuminanceLux, 90000.0f, 1e-3f);
	EXPECT_NEAR(pointLight.GetComponent<PointLightComponent>().luminousPowerLm, 12345.0f, 1e-3f);
	EXPECT_NEAR(pointLight.GetComponent<PointLightComponent>().radius, 15.0f, 1e-3f);
	EXPECT_NEAR(spotLight.GetComponent<SpotLightComponent>().outerConeAngle, 0.6f, 1e-4f);
	EXPECT_NEAR(windObj.GetComponent<WindComponent>().baseSpeed, 6.5f, 1e-4f);
	EXPECT_NEAR(windObj.GetComponent<WindComponent>().windTime, 12.0f, 1e-4f);

	// Repeatability: calling Restore again yields the exact same state.
	prop.GetTransform().SetPosition(123.0f, 456.0f, 789.0f);
	backup.Restore(scene);
	EXPECT_NEAR(prop.GetTransform().position.GetX(), 4.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().position.GetY(), 5.0f, 1e-4f);
	EXPECT_NEAR(prop.GetTransform().position.GetZ(), 6.0f, 1e-4f);
}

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

#include <Editor/EditorSceneSnapshot.hpp>
#include <Editor/ViewportGizmo.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <cmath>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(ViewportGizmoMath, ProjectWorldToScreenAndRayRoundTrip)
{
	const Matrix4 view = Matrix4::Identity.Translate(0.0f, 0.0f, -10.0f);
	const Matrix4 proj = Matrix4::Perspective(60.0f, 16.0f / 9.0f, 0.1f, 1000.0f);
	const Matrix4 viewProj = proj * view;
	const Matrix4 invViewProj = viewProj.Inverted();

	const ImVec2  vpMin(100.0f, 50.0f);
	const ImVec2  vpSize(1280.0f, 720.0f);
	const Vector3 worldPt(2.5f, -1.2f, 0.0f);

	ImVec2 screenPt{};
	float  depth = 0.0f;
	ASSERT_TRUE(ProjectWorldToScreen(worldPt, viewProj, vpMin, vpSize, screenPt, &depth));
	EXPECT_GT(depth, 0.0f);
	EXPECT_LT(depth, 1.0f);

	Vector3 rayOrigin{}, rayDir{};
	ASSERT_TRUE(ScreenToWorldRay(screenPt, vpMin, vpSize, invViewProj, rayOrigin, rayDir));

	// Ray should pass through worldPt.
	const Vector3 toPt = worldPt - rayOrigin;
	const float	  t = toPt.GetX() * rayDir.GetX() + toPt.GetY() * rayDir.GetY() + toPt.GetZ() * rayDir.GetZ();
	ASSERT_GT(t, 0.0f);
	const Vector3 reconstructed = rayOrigin + rayDir * t;
	EXPECT_NEAR(reconstructed.GetX(), worldPt.GetX(), 1e-3f);
	EXPECT_NEAR(reconstructed.GetY(), worldPt.GetY(), 1e-3f);
	EXPECT_NEAR(reconstructed.GetZ(), worldPt.GetZ(), 1e-3f);
}

TEST(ViewportGizmoMath, ClosestPointOnAxisToRayMatchesTranslation)
{
	const Vector3 rayOrigin(3.0f, 2.0f, 10.0f);
	const Vector3 rayDir(0.0f, 0.0f, -1.0f);

	float paramX = 0.0f;
	ASSERT_TRUE(ClosestPointOnAxisToRay(rayOrigin, rayDir, Vector3::Zero, Vector3::Right, paramX));
	EXPECT_NEAR(paramX, 3.0f, 1e-4f);

	float paramY = 0.0f;
	ASSERT_TRUE(ClosestPointOnAxisToRay(rayOrigin, rayDir, Vector3::Zero, Vector3::Up, paramY));
	EXPECT_NEAR(paramY, 2.0f, 1e-4f);

	// Parallel ray & axis returns false cleanly.
	float parallelParam = 0.0f;
	EXPECT_FALSE(ClosestPointOnAxisToRay(rayOrigin, rayDir, Vector3::Zero, Vector3::Forward, parallelParam));
}

TEST(ViewportGizmoMath, IntersectRayWithPlaneComputesExactHit)
{
	const Vector3 rayOrigin(2.0f, 5.0f, 3.0f);
	const Vector3 rayDir(0.0f, -1.0f, 0.0f);

	Vector3 hit{};
	ASSERT_TRUE(IntersectRayWithPlane(rayOrigin, rayDir, Vector3(0.0f, 1.0f, 0.0f), Vector3::Up, hit));
	EXPECT_NEAR(hit.GetX(), 2.0f, 1e-4f);
	EXPECT_NEAR(hit.GetY(), 1.0f, 1e-4f);
	EXPECT_NEAR(hit.GetZ(), 3.0f, 1e-4f);

	// Parallel ray returns false.
	EXPECT_FALSE(IntersectRayWithPlane(rayOrigin, Vector3::Right, Vector3::Zero, Vector3::Up, hit));
}

TEST(ViewportGizmoMath, DistancePointToSegment2D)
{
	EXPECT_NEAR(DistancePointToSegment2D(ImVec2(5.0f, 3.0f), ImVec2(0.0f, 0.0f), ImVec2(10.0f, 0.0f)), 3.0f, 1e-4f);
	EXPECT_NEAR(DistancePointToSegment2D(ImVec2(-4.0f, 3.0f), ImVec2(0.0f, 0.0f), ImVec2(10.0f, 0.0f)), 5.0f, 1e-4f);
	EXPECT_NEAR(DistancePointToSegment2D(ImVec2(13.0f, 4.0f), ImVec2(0.0f, 0.0f), ImVec2(10.0f, 0.0f)), 5.0f, 1e-4f);
}

TEST(ViewportGizmoMath, LocalSpaceConversionWithParentHierarchy)
{
	const Vector3	 parentPos(10.0f, 2.0f, -5.0f);
	const Quaternion parentRot = Quaternion::AngleAxis(90.0f, Vector3::Up);
	const Vector3	 parentScale(1.0f, 1.0f, 1.0f);
	const Matrix4	 parentWorld = Matrix4::TRS(parentPos, parentRot, parentScale);
	const Matrix4	 parentInvWorld = parentWorld.Inverted();

	const Vector3 desiredWorldPos(10.0f, 2.0f, -8.0f);
	const Vector3 localPos = ComputeLocalPositionFromWorld(desiredWorldPos, parentInvWorld);
	const Vector3 roundTripPos = parentWorld.TransformPoint(localPos);
	EXPECT_NEAR(roundTripPos.GetX(), desiredWorldPos.GetX(), 1e-4f);
	EXPECT_NEAR(roundTripPos.GetY(), desiredWorldPos.GetY(), 1e-4f);
	EXPECT_NEAR(roundTripPos.GetZ(), desiredWorldPos.GetZ(), 1e-4f);

	const Quaternion desiredWorldRot = Quaternion::AngleAxis(135.0f, Vector3::Up);
	const Quaternion localRot = ComputeLocalRotationFromWorld(desiredWorldRot, parentRot);
	const Quaternion roundTripRot = (parentRot * localRot).Normalized();
	EXPECT_NEAR(std::abs(
		roundTripRot.GetW() * desiredWorldRot.GetW() +
		roundTripRot.GetX() * desiredWorldRot.GetX() +
		roundTripRot.GetY() * desiredWorldRot.GetY() +
		roundTripRot.GetZ() * desiredWorldRot.GetZ()),
		1.0f, 1e-4f);
}

TEST(EditorSceneSnapshot, TracksActiveCameraAndParentTransforms)
{
	Scene scene(nullptr);

	SceneObject activeCam = scene.InitCamera(55.0f, 0.1f, 1000.0f);
	activeCam.GetTransform().SetPosition(0.0f, 5.0f, 10.0f);

	SceneObject secondaryCam = scene.CreateObject("SecondaryCamera");
	secondaryCam.AddComponent<CameraComponent>();
	secondaryCam.GetTransform().SetPosition(10.0f, 5.0f, 0.0f);

	SceneObject parent = scene.CreateObject("Parent");
	parent.GetTransform().SetPosition(5.0f, 0.0f, 0.0f);
	SceneObject child = scene.CreateObject("Child");
	child.GetTransform().SetPosition(0.0f, 3.0f, 0.0f);
	child.SetParent(parent);

	LightData pt{};
	pt.position = Vector3(2.0f, 1.0f, 4.0f);
	pt.color = Vector3(1.0f, 0.2f, 0.1f);
	SceneObject lamp = scene.AddPointLight(pt, "Lamp");

	TransformSystem::UpdateTransforms(scene.GetRegistry());
	CameraSystem::UpdateCameras(scene.GetRegistry());

	EditorSceneSnapshot snapshot;
	ExtractEditorSceneSnapshot(scene, snapshot);

	EXPECT_EQ(snapshot.activeCameraEntity, activeCam.GetEntity());

	const EditorEntitySnapshot* secSnap = snapshot.Find(secondaryCam.GetEntity());
	ASSERT_NE(secSnap, nullptr);
	EXPECT_TRUE(secSnap->hasCamera);
	EXPECT_NE(secSnap->entity, snapshot.activeCameraEntity);

	const EditorEntitySnapshot* childSnap = snapshot.Find(child.GetEntity());
	ASSERT_NE(childSnap, nullptr);
	EXPECT_NEAR(childSnap->worldMatrix.GetTranslation().GetX(), 5.0f, 1e-4f);
	EXPECT_NEAR(childSnap->worldMatrix.GetTranslation().GetY(), 3.0f, 1e-4f);
	EXPECT_NEAR(childSnap->parentWorldMatrix.GetTranslation().GetX(), 5.0f, 1e-4f);

	const EditorEntitySnapshot* lampSnap = snapshot.Find(lamp.GetEntity());
	ASSERT_NE(lampSnap, nullptr);
	EXPECT_TRUE(lampSnap->hasPointLight);
	EXPECT_NEAR(lampSnap->pointLightColor.GetX(), 1.0f, 1e-4f);
	EXPECT_NEAR(lampSnap->pointLightColor.GetY(), 0.2f, 1e-4f);
	EXPECT_NEAR(lampSnap->pointLightColor.GetZ(), 0.1f, 1e-4f);
}

#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	void ExpectTranslation(const Matrix4& matrix, const float x, const float y, const float z)
	{
		const Vector3 translation = matrix.GetTranslation();
		EXPECT_FLOAT_EQ(translation.GetX(), x);
		EXPECT_FLOAT_EQ(translation.GetY(), y);
		EXPECT_FLOAT_EQ(translation.GetZ(), z);
	}

	void ExpectIdentity(const Matrix4& matrix)
	{
		const Vector3 translation = matrix.GetTranslation();
		EXPECT_NEAR(translation.GetX(), 0.0f, 1e-5f);
		EXPECT_NEAR(translation.GetY(), 0.0f, 1e-5f);
		EXPECT_NEAR(translation.GetZ(), 0.0f, 1e-5f);
		EXPECT_NEAR(matrix.Value()[0][0], 1.0f, 1e-5f);
		EXPECT_NEAR(matrix.Value()[1][1], 1.0f, 1e-5f);
		EXPECT_NEAR(matrix.Value()[2][2], 1.0f, 1e-5f);
		EXPECT_NEAR(matrix.Value()[3][3], 1.0f, 1e-5f);
	}
}

TEST(CameraSystemTest, RootCameraViewMatrixMatchesLegacyFormula)
{
	entt::registry	   registry;
	const entt::entity entity = registry.create();
	auto&			   transform = registry.emplace<TransformComponent>(entity);
	registry.emplace<HierarchyComponent>(entity);
	auto& camera = registry.emplace<CameraComponent>(entity);

	transform.SetPosition(Vector3(2.0f, 3.0f, 4.0f));
	transform.SetRotation(Quaternion::AngleAxis(30.0f, Vector3::Up));
	TransformSystem::UpdateTransforms(registry);

	CameraSystem::UpdateCamera(registry, entity);

	// Legacy formula: rotate(orientation.Conjugated()) * translate(-position)
	const Matrix4 expected = Matrix4(transform.rotation.Conjugated()) * Matrix4::Identity.Translate(-transform.position);
	EXPECT_EQ(camera.viewMatrix, expected);

	// The view matrix is the inverse of the camera's world matrix (unit scale).
	ExpectIdentity(transform.worldMatrix * camera.viewMatrix);
}

TEST(CameraSystemTest, WorldPositionIsCachedFromWorldMatrix)
{
	entt::registry	   registry;
	const entt::entity parent = registry.create();
	registry.emplace<TransformComponent>(parent).SetPosition(Vector3(10.0f, 0.0f, 0.0f));
	registry.emplace<HierarchyComponent>(parent);

	const entt::entity child = registry.create();
	auto&			   transform = registry.emplace<TransformComponent>(child);
	transform.SetPosition(Vector3(0.0f, 1.0f, 0.0f));
	auto& childHierarchy = registry.emplace<HierarchyComponent>(child);
	childHierarchy.parent = parent;
	registry.get<HierarchyComponent>(parent).firstChild = child;
	auto& camera = registry.emplace<CameraComponent>(child);

	TransformSystem::UpdateTransforms(registry);
	CameraSystem::UpdateCamera(registry, child);

	EXPECT_FLOAT_EQ(camera.worldPosition.GetX(), 10.0f);
	EXPECT_FLOAT_EQ(camera.worldPosition.GetY(), 1.0f);
	EXPECT_FLOAT_EQ(camera.worldPosition.GetZ(), 0.0f);

	// Parented camera: view must still be the inverse of the world matrix.
	ExpectIdentity(transform.worldMatrix * camera.viewMatrix);
}

TEST(CameraSystemTest, UpdateProcessesEveryCameraEntity)
{
	Scene		 scene(nullptr);
	CameraSystem system;

	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);
	camera.GetTransform().SetPosition(Vector3(1.0f, 2.0f, 3.0f));

	TransformSystem::UpdateTransforms(scene.GetRegistry());
	system.Update(scene, 0.016f);

	const auto& cameraComp = camera.GetComponent<CameraComponent>();
	ExpectTranslation(cameraComp.viewMatrix, -1.0f, -2.0f, -3.0f);
	EXPECT_FLOAT_EQ(cameraComp.worldPosition.GetX(), 1.0f);
	EXPECT_FLOAT_EQ(cameraComp.worldPosition.GetY(), 2.0f);
	EXPECT_FLOAT_EQ(cameraComp.worldPosition.GetZ(), 3.0f);
}

TEST(CameraSystemTest, SceneCameraLookupHelper)
{
	Scene scene(nullptr);
	EXPECT_FALSE(scene.HasCamera());
	EXPECT_FALSE(scene.GetCamera().IsValid());

	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);
	EXPECT_TRUE(scene.HasCamera());
	EXPECT_EQ(scene.GetCamera().GetEntity(), camera.GetEntity());
	EXPECT_TRUE(scene.GetCamera().HasComponent<CameraComponent>());

	// Re-initializing replaces the previous camera entity.
	SceneObject newCamera = scene.InitCamera(60.0f, 0.5f, 500.0f);
	EXPECT_TRUE(scene.HasCamera());
	EXPECT_EQ(scene.GetCamera().GetEntity(), newCamera.GetEntity());
	EXPECT_FALSE(scene.GetRegistry().valid(camera.GetEntity()));
	EXPECT_FLOAT_EQ(newCamera.GetComponent<CameraComponent>().fov, 60.0f);
}

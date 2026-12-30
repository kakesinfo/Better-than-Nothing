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

TEST(CameraSystemTest, WorldPositionAndViewAreCachedForRotatedParent)
{
	entt::registry	   registry;
	const entt::entity parent = registry.create();
	auto&			   parentTransform = registry.emplace<TransformComponent>(parent);
	parentTransform.SetPosition(Vector3(10.0f, 0.0f, 0.0f));
	parentTransform.SetRotation(Quaternion::AngleAxis(90.0f, Vector3::Up));
	registry.emplace<HierarchyComponent>(parent);

	const entt::entity child = registry.create();
	auto&			   transform = registry.emplace<TransformComponent>(child);
	transform.SetPosition(Vector3(1.0f, 0.0f, 0.0f));
	auto& childHierarchy = registry.emplace<HierarchyComponent>(child);
	childHierarchy.parent = parent;
	registry.get<HierarchyComponent>(parent).firstChild = child;
	auto& camera = registry.emplace<CameraComponent>(child);

	TransformSystem::UpdateTransforms(registry);
	CameraSystem::UpdateCamera(registry, child);

	// +90° yaw maps the child's local +X offset to world -Z.
	EXPECT_NEAR(camera.worldPosition.GetX(), 10.0f, 1e-5f);
	EXPECT_NEAR(camera.worldPosition.GetY(), 0.0f, 1e-5f);
	EXPECT_NEAR(camera.worldPosition.GetZ(), -1.0f, 1e-5f);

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

TEST(CameraSystemTest, UpdateCamerasInitializesCachedStateAfterSceneSetup)
{
	Scene		scene(nullptr);
	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);
	camera.GetTransform().SetPosition(Vector3(4.0f, 5.0f, 6.0f));

	// Same initialization sequence as Engine::Run after application OnEnable.
	TransformSystem::UpdateTransforms(scene.GetRegistry());
	CameraSystem::UpdateCameras(scene.GetRegistry());

	const auto& cameraComp = camera.GetComponent<CameraComponent>();
	ExpectTranslation(cameraComp.viewMatrix, -4.0f, -5.0f, -6.0f);
	EXPECT_FLOAT_EQ(cameraComp.worldPosition.GetX(), 4.0f);
	EXPECT_FLOAT_EQ(cameraComp.worldPosition.GetY(), 5.0f);
	EXPECT_FLOAT_EQ(cameraComp.worldPosition.GetZ(), 6.0f);
}

TEST(CameraSystemTest, MissingCameraComponentsInvalidateLookup)
{
	Scene		scene(nullptr);
	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);

	camera.RemoveComponent<CameraComponent>();
	EXPECT_FALSE(scene.HasCamera());
	EXPECT_FALSE(scene.GetCamera().IsValid());

	// Reinitialization must destroy the previous entity even without its component.
	const entt::entity strippedEntity = camera.GetEntity();
	camera = scene.InitCamera(60.0f, 0.1f, 1000.0f);
	EXPECT_TRUE(scene.HasCamera());
	EXPECT_FALSE(scene.GetRegistry().valid(strippedEntity));

	camera.RemoveComponent<TransformComponent>();
	EXPECT_FALSE(scene.HasCamera());
	EXPECT_FALSE(scene.GetCamera().IsValid());
}

TEST(CameraSystemTest, DestroyingCameraEntityInvalidatesLookup)
{
	Scene		scene(nullptr);
	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);

	scene.DestroyEntity(camera.GetEntity());

	EXPECT_FALSE(scene.HasCamera());
	EXPECT_FALSE(scene.GetCamera().IsValid());
	EXPECT_NO_THROW(scene.DestroyEntity(camera.GetEntity()));
}

TEST(CameraSystemTest, DestroyingCameraParentInvalidatesLookup)
{
	Scene		scene(nullptr);
	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);
	SceneObject parent = scene.CreateObject("CameraRig");
	camera.SetParent(parent);

	scene.DestroyEntity(parent.GetEntity());

	EXPECT_FALSE(scene.GetRegistry().valid(camera.GetEntity()));
	EXPECT_FALSE(scene.HasCamera());
	EXPECT_FALSE(scene.GetCamera().IsValid());
}

TEST(CameraSystemTest, TracksPreviousStateAndResetsOnTeleport)
{
	entt::registry	   registry;
	const entt::entity entity = registry.create();
	auto&			   transform = registry.emplace<TransformComponent>(entity);
	registry.emplace<HierarchyComponent>(entity);
	auto& camera = registry.emplace<CameraComponent>(entity);

	transform.SetPosition(Vector3(0.0f, 2.0f, 10.0f));
	transform.SetRotation(Quaternion::AngleAxis(0.0f, Vector3::Up));
	TransformSystem::UpdateTransforms(registry);
	CameraSystem::UpdateCamera(registry, entity);

	EXPECT_TRUE(camera.hasPrevState);
	EXPECT_FLOAT_EQ(camera.prevWorldPosition.GetZ(), 10.0f);
	EXPECT_FLOAT_EQ(camera.worldPosition.GetZ(), 10.0f);

	transform.SetPosition(Vector3(0.0f, 2.0f, 6.0f));
	TransformSystem::UpdateTransforms(registry);
	CameraSystem::UpdateCamera(registry, entity);

	EXPECT_FLOAT_EQ(camera.prevWorldPosition.GetZ(), 10.0f);
	EXPECT_FLOAT_EQ(camera.worldPosition.GetZ(), 6.0f);

	transform.SetPosition(Vector3(100.0f, 2.0f, 100.0f));
	transform.ResetInterpolationHistory();
	camera.ResetInterpolationHistory();
	TransformSystem::UpdateTransforms(registry);
	CameraSystem::UpdateCamera(registry, entity);

	EXPECT_FLOAT_EQ(camera.prevWorldPosition.GetX(), 100.0f);
	EXPECT_FLOAT_EQ(camera.prevWorldPosition.GetZ(), 100.0f);
	EXPECT_FLOAT_EQ(camera.worldPosition.GetX(), 100.0f);
	EXPECT_FLOAT_EQ(camera.worldPosition.GetZ(), 100.0f);
}

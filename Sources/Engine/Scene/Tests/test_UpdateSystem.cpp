#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/UpdateSystem.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(UpdateSystemTest, CallbackIsInvokedWithDeltaTime)
{
	Scene		 scene(nullptr);
	UpdateSystem system;

	int			callCount = 0;
	float		receivedDeltaTime = 0.0f;
	SceneObject obj = scene.CreateObject("spinner");
	obj.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject&, const float deltaTime) {
		++callCount;
		receivedDeltaTime = deltaTime;
	};

	system.Update(scene, 0.25f);

	EXPECT_EQ(callCount, 1);
	EXPECT_FLOAT_EQ(receivedDeltaTime, 0.25f);
}

TEST(UpdateSystemTest, EntitiesWithoutUpdateComponentAreSkipped)
{
	Scene		 scene(nullptr);
	UpdateSystem system;

	scene.CreateObject("plain");
	EXPECT_NO_THROW(system.Update(scene, 0.016f));
}

TEST(UpdateSystemTest, CallbackSpawningEntitiesDoesNotRunThemUntilNextFrame)
{
	Scene		 scene(nullptr);
	UpdateSystem system;

	int			spawnerCalls = 0;
	int			spawnedCalls = 0;
	SceneObject spawner = scene.CreateObject("spawner");
	spawner.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject& obj, float) {
		++spawnerCalls;
		if (spawnerCalls == 1)
		{
			SceneObject spawned = obj.GetScene()->CreateObject("spawned");
			spawned.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject&, float) { ++spawnedCalls; };
		}
	};

	// The snapshot is taken before callbacks run: the spawned entity must not
	// be updated during the frame that created it.
	system.Update(scene, 0.016f);
	EXPECT_EQ(spawnerCalls, 1);
	EXPECT_EQ(spawnedCalls, 0);

	system.Update(scene, 0.016f);
	EXPECT_EQ(spawnerCalls, 2);
	EXPECT_EQ(spawnedCalls, 1);
}

TEST(UpdateSystemTest, CallbackDestroyingEntitiesIsSafe)
{
	Scene		 scene(nullptr);
	UpdateSystem system;

	int				   destroyerCalls = 0;
	int				   victimCalls = 0;
	SceneObject		   destroyer = scene.CreateObject("destroyer");
	SceneObject		   victim = scene.CreateObject("victim");
	const entt::entity victimEntity = victim.GetEntity();

	destroyer.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject& obj, float) {
		++destroyerCalls;
		obj.GetScene()->DestroyEntity(victimEntity);
	};
	victim.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject&, float) { ++victimCalls; };

	EXPECT_NO_THROW(system.Update(scene, 0.016f));
	EXPECT_EQ(destroyerCalls, 1);
	EXPECT_LE(victimCalls, 1);
	EXPECT_FALSE(scene.GetRegistry().valid(victimEntity));
}

TEST(UpdateSystemTest, EmptyCallbackIsSkipped)
{
	Scene		 scene(nullptr);
	UpdateSystem system;
	SceneObject	 obj = scene.CreateObject("empty-callback");
	obj.AddComponent<UpdateComponent>();

	EXPECT_NO_THROW(system.Update(scene, 0.016f));
}

TEST(UpdateSystemTest, CallbackCanDestroyItsOwnEntity)
{
	Scene		 scene(nullptr);
	UpdateSystem system;

	int				   callCount = 0;
	SceneObject		   obj = scene.CreateObject("self-destroyer");
	const entt::entity entity = obj.GetEntity();
	obj.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject& self, float) {
		++callCount;
		self.Destroy();
	};

	EXPECT_NO_THROW(system.Update(scene, 0.016f));
	EXPECT_EQ(callCount, 1);
	EXPECT_FALSE(scene.GetRegistry().valid(entity));

	EXPECT_NO_THROW(system.Update(scene, 0.016f));
	EXPECT_EQ(callCount, 1);
}

TEST(UpdateSystemTest, CallbackCanRemoveItsOwnComponent)
{
	Scene		 scene(nullptr);
	UpdateSystem system;

	int			callCount = 0;
	SceneObject obj = scene.CreateObject("self-remover");
	obj.AddComponent<UpdateComponent>().onUpdate = [&](SceneObject& self, float) {
		++callCount;
		self.RemoveComponent<UpdateComponent>();
	};

	EXPECT_NO_THROW(system.Update(scene, 0.016f));
	EXPECT_EQ(callCount, 1);
	EXPECT_FALSE(obj.HasComponent<UpdateComponent>());

	EXPECT_NO_THROW(system.Update(scene, 0.016f));
	EXPECT_EQ(callCount, 1);
}

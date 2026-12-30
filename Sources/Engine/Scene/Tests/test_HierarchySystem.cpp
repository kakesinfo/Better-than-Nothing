#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/HierarchySystem.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	entt::entity MakeNode(entt::registry& registry)
	{
		const entt::entity e = registry.create();
		auto&			   t = registry.emplace<TransformComponent>(e);
		t.dirty = false;
		registry.emplace<HierarchyComponent>(e);
		return e;
	}
}

TEST(HierarchySystemTest, SetParentAndRemoveParentLinkAndMarkDirty)
{
	entt::registry	   registry;
	const entt::entity parent = MakeNode(registry);
	const entt::entity child = MakeNode(registry);

	HierarchySystem::SetParent(registry, child, parent);

	const auto& pH = registry.get<HierarchyComponent>(parent);
	const auto& cH = registry.get<HierarchyComponent>(child);
	EXPECT_EQ(cH.parent, parent);
	EXPECT_TRUE(cH.prevSibling == entt::null);
	EXPECT_TRUE(cH.nextSibling == entt::null);
	EXPECT_EQ(pH.firstChild, child);
	EXPECT_EQ(pH.childCount, 1u);
	EXPECT_TRUE(registry.get<TransformComponent>(child).dirty);

	registry.get<TransformComponent>(child).dirty = false;
	HierarchySystem::RemoveParent(registry, child);

	EXPECT_TRUE(cH.parent == entt::null);
	EXPECT_TRUE(cH.prevSibling == entt::null);
	EXPECT_TRUE(cH.nextSibling == entt::null);
	EXPECT_TRUE(pH.firstChild == entt::null);
	EXPECT_EQ(pH.childCount, 0u);
	EXPECT_TRUE(registry.get<TransformComponent>(child).dirty);
}

TEST(HierarchySystemTest, SetParentWithNullDetachesChild)
{
	entt::registry	   registry;
	const entt::entity parent = MakeNode(registry);
	const entt::entity child = MakeNode(registry);

	HierarchySystem::SetParent(registry, child, parent);
	registry.get<TransformComponent>(child).dirty = false;

	HierarchySystem::SetParent(registry, child, entt::null);

	EXPECT_TRUE(registry.get<HierarchyComponent>(child).parent == entt::null);
	EXPECT_EQ(registry.get<HierarchyComponent>(parent).childCount, 0u);
	EXPECT_TRUE(registry.get<TransformComponent>(child).dirty);
}

TEST(HierarchySystemTest, SiblingLinksStayConsistentWhenDetachingHeadMiddleTail)
{
	entt::registry	   registry;
	const entt::entity parent = MakeNode(registry);
	const entt::entity a = MakeNode(registry);
	const entt::entity b = MakeNode(registry);
	const entt::entity c = MakeNode(registry);

	// Prepended in order: firstChild -> c -> b -> a
	HierarchySystem::SetParent(registry, a, parent);
	HierarchySystem::SetParent(registry, b, parent);
	HierarchySystem::SetParent(registry, c, parent);

	const auto& pH = registry.get<HierarchyComponent>(parent);
	EXPECT_EQ(pH.childCount, 3u);
	EXPECT_EQ(pH.firstChild, c);
	EXPECT_EQ(registry.get<HierarchyComponent>(c).nextSibling, b);
	EXPECT_EQ(registry.get<HierarchyComponent>(b).prevSibling, c);
	EXPECT_EQ(registry.get<HierarchyComponent>(b).nextSibling, a);
	EXPECT_EQ(registry.get<HierarchyComponent>(a).prevSibling, b);

	// Detach middle (b): c <-> a
	HierarchySystem::RemoveParent(registry, b);
	EXPECT_EQ(pH.childCount, 2u);
	EXPECT_EQ(pH.firstChild, c);
	EXPECT_EQ(registry.get<HierarchyComponent>(c).nextSibling, a);
	EXPECT_EQ(registry.get<HierarchyComponent>(a).prevSibling, c);
	EXPECT_TRUE(registry.get<HierarchyComponent>(b).prevSibling == entt::null);
	EXPECT_TRUE(registry.get<HierarchyComponent>(b).nextSibling == entt::null);

	// Detach head (c): firstChild -> a
	HierarchySystem::RemoveParent(registry, c);
	EXPECT_EQ(pH.childCount, 1u);
	EXPECT_EQ(pH.firstChild, a);
	EXPECT_TRUE(registry.get<HierarchyComponent>(a).prevSibling == entt::null);

	// Detach tail (a): empty
	HierarchySystem::RemoveParent(registry, a);
	EXPECT_EQ(pH.childCount, 0u);
	EXPECT_TRUE(pH.firstChild == entt::null);
}

TEST(HierarchySystemTest, ReparentingMovesChildBetweenParents)
{
	entt::registry	   registry;
	const entt::entity p1 = MakeNode(registry);
	const entt::entity p2 = MakeNode(registry);
	const entt::entity child = MakeNode(registry);

	HierarchySystem::SetParent(registry, child, p1);
	registry.get<TransformComponent>(child).dirty = false;

	HierarchySystem::SetParent(registry, child, p2);

	EXPECT_EQ(registry.get<HierarchyComponent>(p1).childCount, 0u);
	EXPECT_TRUE(registry.get<HierarchyComponent>(p1).firstChild == entt::null);
	EXPECT_EQ(registry.get<HierarchyComponent>(p2).childCount, 1u);
	EXPECT_EQ(registry.get<HierarchyComponent>(p2).firstChild, child);
	EXPECT_EQ(registry.get<HierarchyComponent>(child).parent, p2);
	EXPECT_TRUE(registry.get<TransformComponent>(child).dirty);
}

TEST(HierarchySystemTest, PreventsSelfAndAncestorCycles)
{
	entt::registry	   registry;
	const entt::entity a = MakeNode(registry);
	const entt::entity b = MakeNode(registry);
	const entt::entity c = MakeNode(registry);

	// Self cycle
	HierarchySystem::SetParent(registry, a, a);
	EXPECT_TRUE(registry.get<HierarchyComponent>(a).parent == entt::null);

	// Chain a -> b -> c
	HierarchySystem::SetParent(registry, b, a);
	HierarchySystem::SetParent(registry, c, b);

	EXPECT_TRUE(HierarchySystem::IsDescendantOf(registry, c, a));
	EXPECT_TRUE(HierarchySystem::IsDescendantOf(registry, c, b));
	EXPECT_TRUE(HierarchySystem::IsDescendantOf(registry, b, a));
	EXPECT_FALSE(HierarchySystem::IsDescendantOf(registry, a, c));

	// Direct 2-node cycle attempt
	HierarchySystem::SetParent(registry, a, b);
	EXPECT_TRUE(registry.get<HierarchyComponent>(a).parent == entt::null);

	// Indirect 3-node cycle attempt
	HierarchySystem::SetParent(registry, a, c);
	EXPECT_TRUE(registry.get<HierarchyComponent>(a).parent == entt::null);
}

TEST(HierarchySystemTest, DestroyEntityRecursesDetachesAndInvalidatesTrackedHandle)
{
	entt::registry	   registry;
	const entt::entity root = MakeNode(registry);
	const entt::entity branch = MakeNode(registry);
	const entt::entity leaf = MakeNode(registry);
	const entt::entity sibling = MakeNode(registry);

	HierarchySystem::SetParent(registry, branch, root);
	HierarchySystem::SetParent(registry, sibling, root);
	HierarchySystem::SetParent(registry, leaf, branch);

	entt::entity tracked = leaf;
	HierarchySystem::DestroyEntity(registry, branch, &tracked);

	EXPECT_FALSE(registry.valid(branch));
	EXPECT_FALSE(registry.valid(leaf));
	EXPECT_TRUE(tracked == entt::null);

	EXPECT_TRUE(registry.valid(root));
	EXPECT_TRUE(registry.valid(sibling));
	EXPECT_EQ(registry.get<HierarchyComponent>(root).childCount, 1u);
	EXPECT_EQ(registry.get<HierarchyComponent>(root).firstChild, sibling);

	// Direct invalidation
	tracked = sibling;
	HierarchySystem::DestroyEntity(registry, sibling, &tracked);
	EXPECT_FALSE(registry.valid(sibling));
	EXPECT_TRUE(tracked == entt::null);
	EXPECT_EQ(registry.get<HierarchyComponent>(root).childCount, 0u);
}

TEST(HierarchySystemTest, SceneDestroyEntityDelegatesAndInvalidatesCamera)
{
	Scene		scene(nullptr);
	SceneObject parent = scene.CreateObject("parent");
	SceneObject camera = scene.InitCamera(55.0f, 0.1f, 100.0f);
	camera.SetParent(parent);

	ASSERT_TRUE(scene.HasCamera());
	scene.DestroyEntity(parent.GetEntity());

	EXPECT_FALSE(scene.HasCamera());
	EXPECT_TRUE(scene.GetCameraEntity() == entt::null);
	EXPECT_FALSE(scene.GetRegistry().valid(parent.GetEntity()));
	EXPECT_FALSE(scene.GetRegistry().valid(camera.GetEntity()));
}

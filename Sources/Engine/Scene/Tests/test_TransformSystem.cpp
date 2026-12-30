#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <entt/entt.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	entt::entity CreateTransformEntity(entt::registry& registry, const Vector3& position = Vector3::Zero)
	{
		const entt::entity entity = registry.create();
		registry.emplace<TransformComponent>(entity).SetPosition(position);
		registry.emplace<HierarchyComponent>(entity);
		return entity;
	}

	void LinkParent(entt::registry& registry, const entt::entity child, const entt::entity parent)
	{
		auto& childHierarchy = registry.get<HierarchyComponent>(child);
		auto& parentHierarchy = registry.get<HierarchyComponent>(parent);
		childHierarchy.parent = parent;
		childHierarchy.nextSibling = parentHierarchy.firstChild;
		if (parentHierarchy.firstChild != entt::null)
			registry.get<HierarchyComponent>(parentHierarchy.firstChild).prevSibling = child;
		parentHierarchy.firstChild = child;
		++parentHierarchy.childCount;
		registry.get<TransformComponent>(child).MarkDirty();
	}

	void ExpectTranslation(const Matrix4& matrix, const float x, const float y, const float z)
	{
		const Vector3 translation = matrix.GetTranslation();
		EXPECT_FLOAT_EQ(translation.GetX(), x);
		EXPECT_FLOAT_EQ(translation.GetY(), y);
		EXPECT_FLOAT_EQ(translation.GetZ(), z);
	}
}

TEST(TransformSystemTest, RootWorldMatrixEqualsLocalTRS)
{
	entt::registry	   registry;
	const entt::entity root = CreateTransformEntity(registry, Vector3(1.0f, 2.0f, 3.0f));

	TransformSystem::UpdateTransforms(registry);

	const auto& transform = registry.get<TransformComponent>(root);
	ExpectTranslation(transform.worldMatrix, 1.0f, 2.0f, 3.0f);
	EXPECT_FALSE(transform.dirty);
	EXPECT_TRUE(transform.hasPrevWorldMatrix);
	// First update initializes prevWorldMatrix to the current world matrix.
	EXPECT_EQ(transform.prevWorldMatrix, transform.worldMatrix);
}

TEST(TransformSystemTest, ChildWorldMatrixComposesParentWorld)
{
	entt::registry	   registry;
	const entt::entity parent = CreateTransformEntity(registry, Vector3(10.0f, 0.0f, 0.0f));
	const entt::entity child = CreateTransformEntity(registry, Vector3(0.0f, 1.0f, 0.0f));
	LinkParent(registry, child, parent);

	TransformSystem::UpdateTransforms(registry);

	ExpectTranslation(registry.get<TransformComponent>(parent).worldMatrix, 10.0f, 0.0f, 0.0f);
	ExpectTranslation(registry.get<TransformComponent>(child).worldMatrix, 10.0f, 1.0f, 0.0f);
}

TEST(TransformSystemTest, ParentMovePropagatesDirtyToChildren)
{
	entt::registry	   registry;
	const entt::entity parent = CreateTransformEntity(registry, Vector3(10.0f, 0.0f, 0.0f));
	const entt::entity child = CreateTransformEntity(registry, Vector3(0.0f, 1.0f, 0.0f));
	LinkParent(registry, child, parent);

	TransformSystem::UpdateTransforms(registry);

	// Move the parent only: the child is not dirty itself but must be recomputed
	// because its parent changed (dirty propagation down the hierarchy).
	registry.get<TransformComponent>(parent).SetPosition(Vector3(20.0f, 0.0f, 0.0f));
	TransformSystem::UpdateTransforms(registry);

	const auto& childTransform = registry.get<TransformComponent>(child);
	ExpectTranslation(childTransform.worldMatrix, 20.0f, 1.0f, 0.0f);
	EXPECT_FALSE(childTransform.dirty);
	// prevWorldMatrix keeps the previous frame's world matrix for motion vectors.
	ExpectTranslation(childTransform.prevWorldMatrix, 10.0f, 1.0f, 0.0f);
}

TEST(TransformSystemTest, CleanSubtreeKeepsPreviousWorldMatrix)
{
	entt::registry	   registry;
	const entt::entity root = CreateTransformEntity(registry, Vector3(1.0f, 2.0f, 3.0f));

	TransformSystem::UpdateTransforms(registry);
	const Matrix4 firstWorld = registry.get<TransformComponent>(root).worldMatrix;

	// No mutation between updates: world matrix must stay untouched and
	// prevWorldMatrix tracks the (identical) previous frame value.
	TransformSystem::UpdateTransforms(registry);

	const auto& transform = registry.get<TransformComponent>(root);
	EXPECT_EQ(transform.worldMatrix, firstWorld);
	EXPECT_EQ(transform.prevWorldMatrix, firstWorld);
}

TEST(TransformSystemTest, InverseWorldMatrixIsMaintained)
{
	entt::registry	   registry;
	const entt::entity root = CreateTransformEntity(registry, Vector3(5.0f, 0.0f, 0.0f));

	TransformSystem::UpdateTransforms(registry);

	const auto&	  transform = registry.get<TransformComponent>(root);
	const Matrix4 product = transform.worldMatrix * transform.inverseWorldMatrix;
	ExpectTranslation(product, 0.0f, 0.0f, 0.0f);
	EXPECT_FLOAT_EQ(product.Value()[0][0], 1.0f);
	EXPECT_FLOAT_EQ(product.Value()[1][1], 1.0f);
	EXPECT_FLOAT_EQ(product.Value()[2][2], 1.0f);
}

TEST(TransformSystemTest, ResetInterpolationHistoryIncrementsTeleportGeneration)
{
	entt::registry	   registry;
	const entt::entity root = CreateTransformEntity(registry, Vector3(1.0f, 0.0f, 0.0f));

	TransformSystem::UpdateTransforms(registry);
	auto& transform = registry.get<TransformComponent>(root);
	EXPECT_EQ(transform.teleportGeneration, 0u);
	EXPECT_TRUE(transform.hasPrevWorldMatrix);

	transform.SetPosition(Vector3(50.0f, 0.0f, 0.0f));
	transform.ResetInterpolationHistory();
	EXPECT_EQ(transform.teleportGeneration, 1u);
	EXPECT_FALSE(transform.hasPrevWorldMatrix);

	TransformSystem::UpdateTransforms(registry);
	EXPECT_TRUE(transform.hasPrevWorldMatrix);
	ExpectTranslation(transform.prevWorldMatrix, 50.0f, 0.0f, 0.0f);
	ExpectTranslation(transform.worldMatrix, 50.0f, 0.0f, 0.0f);
}

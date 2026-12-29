/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "Scene/System/TransformSystem.hpp"

#include "Scene/Scene.hpp"
#include "Scene/SceneObject_Components.hpp"

namespace BetterThanNothing
{
	void TransformSystem::Update(Scene& scene, const float deltaTime)
	{
		(void)deltaTime;
		UpdateTransforms(scene.GetRegistry());
	}

	void TransformSystem::UpdateTransforms(entt::registry& registry)
	{
		const auto view = registry.view<TransformComponent>();
		for (const entt::entity entity : view)
		{
			auto& transform = view.get<TransformComponent>(entity);
			if (transform.hasPrevWorldMatrix)
				transform.prevWorldMatrix = transform.worldMatrix;
		}

		for (const entt::entity entity : view)
		{
			const auto* hierarchy = registry.try_get<HierarchyComponent>(entity);
			if (hierarchy && hierarchy->parent != entt::null)
				continue;

			UpdateTransformRecursive(registry, entity, Matrix4::Identity, false);
		}
	}

	void TransformSystem::UpdateTransformRecursive(entt::registry& registry, const entt::entity entity, const Matrix4& parentWorldMatrix, const bool parentDirty)
	{
		auto* transform = registry.try_get<TransformComponent>(entity);
		if (!transform)
			return;

		const bool needsUpdate = transform->dirty || parentDirty;
		if (needsUpdate)
		{
			if (transform->dirty)
				transform->localMatrix = Matrix4::TRS(transform->position, transform->rotation, transform->scale);

			transform->worldMatrix = parentWorldMatrix * transform->localMatrix;
			transform->inverseWorldMatrix = transform->worldMatrix.Inverted();
			transform->dirty = false;
		}

		if (!transform->hasPrevWorldMatrix)
		{
			transform->prevWorldMatrix = transform->worldMatrix;
			transform->hasPrevWorldMatrix = true;
		}

		if (const auto* hierarchy = registry.try_get<HierarchyComponent>(entity))
		{
			entt::entity child = hierarchy->firstChild;
			while (child != entt::null && registry.valid(child))
			{
				entt::entity nextSibling = entt::null;
				if (const auto* childHierarchy = registry.try_get<HierarchyComponent>(child))
					nextSibling = childHierarchy->nextSibling;

				UpdateTransformRecursive(registry, child, transform->worldMatrix, needsUpdate);
				child = nextSibling;
			}
		}
	}
}

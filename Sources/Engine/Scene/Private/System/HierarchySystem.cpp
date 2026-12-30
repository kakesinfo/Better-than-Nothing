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

#include "Scene/System/HierarchySystem.hpp"
#include "Scene/SceneObject_Components.hpp"

namespace BetterThanNothing
{
	bool HierarchySystem::IsDescendantOf(const entt::registry& registry, const entt::entity entity, const entt::entity potentialAncestor)
	{
		if (entity == entt::null || potentialAncestor == entt::null)
			return false;

		entt::entity current = entity;
		while (current != entt::null && registry.valid(current))
		{
			if (current == potentialAncestor)
				return true;

			const auto* hierarchy = registry.try_get<HierarchyComponent>(current);
			if (!hierarchy)
				break;
			current = hierarchy->parent;
		}
		return false;
	}

	void HierarchySystem::DetachFromParent(entt::registry& registry, const entt::entity child)
	{
		auto* childHierarchy = registry.try_get<HierarchyComponent>(child);
		if (!childHierarchy || childHierarchy->parent == entt::null)
			return;

		const entt::entity oldParent = childHierarchy->parent;
		if (registry.valid(oldParent))
		{
			if (auto* parentHierarchy = registry.try_get<HierarchyComponent>(oldParent))
			{
				if (parentHierarchy->firstChild == child)
					parentHierarchy->firstChild = childHierarchy->nextSibling;

				if (parentHierarchy->childCount > 0)
					--parentHierarchy->childCount;
			}
		}

		if (childHierarchy->prevSibling != entt::null && registry.valid(childHierarchy->prevSibling))
		{
			if (auto* prevHierarchy = registry.try_get<HierarchyComponent>(childHierarchy->prevSibling))
				prevHierarchy->nextSibling = childHierarchy->nextSibling;
		}

		if (childHierarchy->nextSibling != entt::null && registry.valid(childHierarchy->nextSibling))
		{
			if (auto* nextHierarchy = registry.try_get<HierarchyComponent>(childHierarchy->nextSibling))
				nextHierarchy->prevSibling = childHierarchy->prevSibling;
		}

		childHierarchy->parent = entt::null;
		childHierarchy->prevSibling = entt::null;
		childHierarchy->nextSibling = entt::null;
	}

	void HierarchySystem::SetParent(entt::registry& registry, const entt::entity child, const entt::entity parent)
	{
		if (child == entt::null || !registry.valid(child))
			return;

		if (parent == entt::null)
		{
			RemoveParent(registry, child);
			return;
		}

		if (!registry.valid(parent) || child == parent || IsDescendantOf(registry, parent, child))
			return;

		auto& childHierarchy = registry.get_or_emplace<HierarchyComponent>(child);
		if (childHierarchy.parent == parent)
			return;

		DetachFromParent(registry, child);

		auto& parentHierarchy = registry.get_or_emplace<HierarchyComponent>(parent);
		childHierarchy.parent = parent;
		childHierarchy.prevSibling = entt::null;
		childHierarchy.nextSibling = parentHierarchy.firstChild;

		if (parentHierarchy.firstChild != entt::null && registry.valid(parentHierarchy.firstChild))
		{
			if (auto* firstHierarchy = registry.try_get<HierarchyComponent>(parentHierarchy.firstChild))
				firstHierarchy->prevSibling = child;
		}

		parentHierarchy.firstChild = child;
		++parentHierarchy.childCount;

		if (auto* transform = registry.try_get<TransformComponent>(child))
			transform->MarkDirty();
	}

	void HierarchySystem::RemoveParent(entt::registry& registry, const entt::entity child)
	{
		if (child == entt::null || !registry.valid(child))
			return;

		DetachFromParent(registry, child);

		if (auto* transform = registry.try_get<TransformComponent>(child))
			transform->MarkDirty();
	}

	void HierarchySystem::DestroyEntity(entt::registry& registry, const entt::entity entity, entt::entity* trackedEntity)
	{
		if (entity == entt::null || !registry.valid(entity))
			return;

		// Do not keep a stale handle to the tracked entity (e.g. primary camera).
		// Recursive destruction reaches this branch when it is destroyed through
		// one of its parents.
		if (trackedEntity != nullptr && *trackedEntity == entity)
			*trackedEntity = entt::null;

		// Recursively destroy all children first
		if (const auto* hierarchy = registry.try_get<HierarchyComponent>(entity))
		{
			entt::entity child = hierarchy->firstChild;
			while (child != entt::null)
			{
				entt::entity nextSibling = entt::null;
				if (const auto* childHierarchy = registry.try_get<HierarchyComponent>(child))
					nextSibling = childHierarchy->nextSibling;

				DestroyEntity(registry, child, trackedEntity);
				child = nextSibling;
			}
		}

		DetachFromParent(registry, entity);
		registry.destroy(entity);
	}
}

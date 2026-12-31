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

#pragma once

#include <entt/entt.hpp>

namespace BetterThanNothing
{
	// Manages parent/child hierarchy mutations and recursive entity destruction
	// on a bare entt::registry so hierarchy logic stays decoupled from Scene and
	// can be unit-tested without constructing a Scene.
	//
	// Preserves cycle prevention, doubly-linked sibling lists, child counts,
	// TransformComponent dirty marking, and optional tracked-handle invalidation
	// (e.g. primary camera entity) during recursive destruction.
	class HierarchySystem
	{
	public:
		static void SetParent(entt::registry& registry, entt::entity child, entt::entity parent);
		static void RemoveParent(entt::registry& registry, entt::entity child);
		static void DetachFromParent(entt::registry& registry, entt::entity child);

		[[nodiscard]] static bool IsDescendantOf(const entt::registry& registry, entt::entity entity, entt::entity potentialAncestor);

		static void DestroyEntity(entt::registry& registry, entt::entity entity, entt::entity* trackedEntity = nullptr);
	};
}

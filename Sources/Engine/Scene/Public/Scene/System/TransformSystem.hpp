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

#include "ISystem.hpp"

#include <Math/Matrix4.hpp>
#include <entt/entt.hpp>

namespace BetterThanNothing
{
	// Propagates local transforms to world matrices through the entity hierarchy:
	// dirty-flag propagation, inverse world matrices and prevWorldMatrix tracking
	// for TAA/motion vectors. Behavior moved out of Scene so that Scene stays a
	// pure data owner; the propagation runs on a bare entt::registry so it can be
	// unit-tested without a Scene.
	class TransformSystem final : public ISystem
	{
	public:
		void						   Update(Scene& scene, float deltaTime) override;
		[[nodiscard]] std::string_view GetName() const override { return "TransformSystem"; }

		static void UpdateTransforms(entt::registry& registry);

	private:
		static void UpdateTransformRecursive(entt::registry& registry, entt::entity entity, const Matrix4& parentWorldMatrix, bool parentDirty);
	};
}

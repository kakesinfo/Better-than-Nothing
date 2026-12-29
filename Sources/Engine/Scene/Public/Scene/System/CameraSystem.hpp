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

#include <entt/entt.hpp>

namespace BetterThanNothing
{
	// Refreshes the cached view state of every camera entity (CameraComponent)
	// from its TransformComponent. Runs after TransformSystem so world matrices
	// are up to date. The projection matrix is not cached here: it depends on
	// the viewport aspect ratio, which is owned by the swap chain.
	class CameraSystem final : public ISystem
	{
	public:
		void						   Update(Scene& scene, float deltaTime) override;
		[[nodiscard]] std::string_view GetName() const override { return "CameraSystem"; }

		// Recomputes the cached view state of every camera entity in the registry.
		static void UpdateCameras(entt::registry& registry);

		// Recomputes the cached view state of a single camera entity.
		static void UpdateCamera(entt::registry& registry, entt::entity entity);
	};
}

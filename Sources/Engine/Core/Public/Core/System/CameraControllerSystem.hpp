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

#include <Scene/System/ISystem.hpp>

namespace BetterThanNothing
{
	// Fly-camera controller: drives every entity holding a CameraControllerComponent
	// (plus CameraComponent/TransformComponent) from the legacy input manager.
	// Left mouse rotates (yaw/pitch, pitch clamped), WASD + Space/LeftShift move.
	// Lives in Core because it is the module that links both Platform (input)
	// and Scene (components); applications only add the component during setup.
	class CameraControllerSystem final : public ISystem
	{
	public:
		void						   Update(Scene& scene, float deltaTime) override;
		[[nodiscard]] std::string_view GetName() const override { return "CameraControllerSystem"; }
	};
}

/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Scene/SceneObject_Components.hpp>
#include <entt/entt.hpp>
#include <unordered_set>
#include <vector>

namespace BetterThanNothing
{
	class Scene;

	// Captures a snapshot of mutable entity components before entering Play mode
	// and restores them on exit so Play runs never clobber Edit-mode authoring.
	class SceneStateBackup
	{
	public:
		void Capture(const Scene& scene);
		void Restore(Scene& scene) const;
		void Clear() noexcept;

		[[nodiscard]] bool HasBackup() const noexcept { return m_hasBackup; }

	private:
		struct EntityBackup
		{
			entt::entity entity = entt::null;

			bool		  hasName = false;
			NameComponent name{};

			bool			   hasHierarchy = false;
			HierarchyComponent hierarchy{};

			bool	   hasTransform = false;
			Vector3	   position = Vector3::Zero;
			Quaternion rotation = Quaternion::Identity;
			Vector3	   scale = Vector3::One;

			bool  hasCamera = false;
			float fov = 55.0f;
			float nearPlane = 0.1f;
			float farPlane = 1000.0f;
			float aperture = 11.0f;
			float shutterSpeed = 1.0f / 125.0f;
			float iso = 100.0f;
			float evCompensation = 0.0f;

			bool  hasCameraController = false;
			float moveSpeed = 12.0f;
			float rotateSpeed = 0.1f;
			float yaw = 0.0f;
			float pitch = 0.0f;

			bool	hasDirectionalLight = false;
			Vector3 dirLightDirection = Vector3(0.0f, -1.0f, 0.0f);
			Vector3 dirLightColor = Vector3::One;
			float	dirLightIlluminanceLux = 100000.0f;

			bool	hasPointLight = false;
			Vector3 pointLightColor = Vector3::One;
			float	pointLightPowerLm = 150000.0f;
			float	pointLightRadius = 25.0f;

			bool	hasSpotLight = false;
			Vector3 spotLightColor = Vector3::One;
			float	spotLightPowerLm = 150000.0f;
			float	spotLightRadius = 25.0f;
			float	spotLightInnerConeAngle = 0.0f;
			float	spotLightOuterConeAngle = 0.7853981634f;

			bool		  hasWind = false;
			WindComponent wind{};
		};

		std::unordered_set<entt::entity> m_capturedEntities;
		std::vector<EntityBackup>		 m_entities;
		bool							 m_hasBackup = false;
	};
}

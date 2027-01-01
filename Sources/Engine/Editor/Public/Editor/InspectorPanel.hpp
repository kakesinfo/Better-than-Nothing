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

#include "Panel.hpp"
#include <entt/entt.hpp>

namespace BetterThanNothing
{
	class Scene;
	struct WindComponent;
	class Quaternion;
	class Vector3;

	// Inspector panel (issue #121): shows properties of the entity selected
	// in the Scene panel. Separate dockable panel — can be moved anywhere.
	// Selection state is shared via Editor::GetSelectedEntity().
	class InspectorPanel final : public Panel
	{
	public:
		explicit InspectorPanel();
		~InspectorPanel() override = default;

		void OnRender(Scene* scene) override;

	private:
		void DrawInspector(Scene* scene);
		void DrawWindInspector(WindComponent& wind, entt::entity entity, bool enqueueCommands);
		void DrawWaterInspector();

		// Shared widget helpers — draw ImGui widgets and modify values in-place.
		// Return true if any value changed. Used by both snapshot and direct paths.
		bool DrawTransformWidgets(Vector3& position, Quaternion& rotation, Vector3& scale);
		bool DrawCameraWidgets(float& aperture, float& shutterSpeed, float& iso, float& evComp, float ev100, float exposure);
		bool DrawDirectionalLightWidgets(Vector3& direction, Vector3& color, float& illuminanceLux);
		bool DrawPointLightWidgets(Vector3& color, float& powerLm, float& radius);
		void DrawMeshInfo(uint64_t meshId, uint64_t materialId, uint64_t textureId);
	};
}

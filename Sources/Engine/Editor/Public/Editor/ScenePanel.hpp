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

#include "Panel.hpp"
#include <entt/entt.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	class Scene;
	class SceneObject;
	struct EditorEntitySnapshot;

	class ScenePanel final : public Panel
	{
	public:
		explicit ScenePanel();
		~ScenePanel() override = default;

		void OnRender(Scene* scene) override;

	private:
		void DrawEntityNode(Scene* scene, entt::entity entity);
		void DrawInspector(Scene* scene);

		// Returns icon label and color for an entity based on its components (issue #121)
		static const char* GetEntityIcon(const EditorEntitySnapshot* snapshot, SceneObject* obj, bool hasChildren, ImVec4& outColor);

		entt::entity m_selectedEntity = entt::null;
	};
}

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
#include <Editor/UiTheme.hpp>
#include <entt/entt.hpp>
#include <imgui.h>
#include <string>

namespace BetterThanNothing
{
	class Scene;
	class SceneObject;
	struct EditorEntitySnapshot;
	struct WindComponent;
	struct WaterSystemComponent;

	class ScenePanel final : public Panel
	{
	public:
		explicit ScenePanel();
		~ScenePanel() override = default;

		void OnRender(Scene* scene) override;

	private:
		void DrawEntityNode(Scene* scene, entt::entity entity);
		bool DrawEntityTreeNode(entt::entity entity, const std::string& name, bool hasChildren, UiTheme::EntityIcon icon, const ImVec4& iconColor);
		void DrawInspector(Scene* scene);
		void DrawWindInspector(WindComponent& wind, entt::entity entity, bool enqueueCommands);
		void DrawWaterInspector(WaterSystemComponent& water, entt::entity entity, bool enqueueCommands);

		// Returns icon type and color for an entity based on its components (issue #121)
		static UiTheme::EntityIcon GetEntityIcon(const EditorEntitySnapshot* snapshot, SceneObject* obj, bool hasChildren, ImVec4& outColor);

		entt::entity m_selectedEntity = entt::null;
	};
}

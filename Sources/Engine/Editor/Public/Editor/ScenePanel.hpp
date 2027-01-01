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

#include <Editor/Panel.hpp>
#include <Editor/UiTheme.hpp>
#include <entt/entity/entity.hpp>
#include <string_view>

namespace BetterThanNothing
{
	struct EditorEntitySnapshot;
	class SceneObject;

	/**
	 * @brief Scene hierarchy panel — tree of entities only.
	 *
	 * The inspector (property editing) lives in the separate InspectorPanel.
	 * Selection state is shared through the Editor (Editor::GetSelectedEntity /
	 * Editor::SetSelectedEntity) so clicking an entity here updates the Inspector.
	 */
	class ScenePanel final : public Panel
	{
	  public:
		explicit ScenePanel();

		void OnRender(Scene* scene) override;

	  private:
		void				  DrawEntityNode(Scene* scene, entt::entity entity);
		bool				  DrawEntityTreeNode(entt::entity entity, std::string_view name, bool hasChildren, UiTheme::EntityIcon icon, const ImVec4& iconColor);
		static UiTheme::EntityIcon GetEntityIcon(const EditorEntitySnapshot* snapshot, SceneObject* obj, bool hasChildren, ImVec4& outColor);
	};
}

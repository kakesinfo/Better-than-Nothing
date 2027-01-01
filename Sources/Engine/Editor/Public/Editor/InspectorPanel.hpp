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
	};
}

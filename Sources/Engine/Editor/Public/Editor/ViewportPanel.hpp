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
#include "ViewportGizmo.hpp"

namespace BetterThanNothing
{
	class Editor;

	// Central viewport panel (issue #60 C2): displays the offscreen scene
	// render inside a docked ImGui window via ImGui::Image().
	// Reports its content region size back to the Editor so the Renderer can
	// resize the offscreen target on the next frame (C3).
	// Also hosts the Play/Stop toolbar button, Edit-mode transform gizmo, and
	// light/camera billboards (issue #123).
	class ViewportPanel final : public Panel
	{
	public:
		explicit ViewportPanel(Editor* editor);
		~ViewportPanel() override = default;

		void			   OnRender(Scene* scene) override;
		[[nodiscard]] bool IsViewportPanel() const override { return true; }

	private:
		Editor*		  m_editor;
		ViewportGizmo m_gizmo;
	};
}

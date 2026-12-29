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

#include <Editor/ViewportPanel.hpp>

#include <Editor/Editor.hpp>
#include <Editor/UiTheme.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	ViewportPanel::ViewportPanel(Editor* editor) : Panel("Viewport"), m_editor(editor)
	{
	}

	void ViewportPanel::OnRender(Scene* scene)
	{
		(void)scene;

		if (!m_editor)
			return;

		// Top accent line (issue #60 A2)
		UiTheme::DrawWindowTopAccent();

		const ImVec2 contentSize = ImGui::GetContentRegionAvail();
		const uint32_t width = static_cast<uint32_t>(contentSize.x > 0.0f ? contentSize.x : 0.0f);
		const uint32_t height = static_cast<uint32_t>(contentSize.y > 0.0f ? contentSize.y : 0.0f);

		// Report content size to the Editor so the Renderer can resize the
		// offscreen target on the next frame (issue #60 C3).
		m_editor->ReportViewportContentSize(width, height);

		// Report hover/focus state for input routing (issue #60 C5).
		const bool hovered = ImGui::IsWindowHovered();
		const bool focused = ImGui::IsWindowFocused();
		m_editor->ReportViewportHoverState(hovered, focused);

		if (m_editor->HasViewportTexture() && width > 0 && height > 0)
		{
			const auto [texWidth, texHeight] = m_editor->GetViewportTextureSize();
			if (texWidth > 0 && texHeight > 0)
			{
				// Draw the offscreen scene render, scaled to fit the content region
				// while preserving aspect ratio.
				const float texAspect = static_cast<float>(texWidth) / static_cast<float>(texHeight);
				const float contentAspect = contentSize.x / contentSize.y;

				ImVec2 drawSize = contentSize;
				ImVec2 uv0 = ImVec2(0.0f, 0.0f);
				ImVec2 uv1 = ImVec2(1.0f, 1.0f);

				if (texAspect > contentAspect)
				{
					// Texture is wider — fit to width, crop top/bottom
					drawSize.y = contentSize.x / texAspect;
					const float crop = (1.0f - drawSize.y / contentSize.y) * 0.5f;
					uv0.y = crop;
					uv1.y = 1.0f - crop;
					drawSize.y = contentSize.y;
				}
				else if (texAspect < contentAspect)
				{
					// Texture is taller — fit to height, crop left/right
					drawSize.x = contentSize.y * texAspect;
					const float crop = (1.0f - drawSize.x / contentSize.x) * 0.5f;
					uv0.x = crop;
					uv1.x = 1.0f - crop;
					drawSize.x = contentSize.x;
				}

				// Center the image in the content region
				const ImVec2 cursorPos = ImGui::GetCursorScreenPos();
				const ImVec2 offset = ImVec2(
					(contentSize.x - drawSize.x) * 0.5f,
					(contentSize.y - drawSize.y) * 0.5f
				);
				ImGui::SetCursorScreenPos(ImVec2(cursorPos.x + offset.x, cursorPos.y + offset.y));

				ImGui::Image(m_editor->GetViewportTextureId(), drawSize, uv0, uv1);
			}
		}
		else
		{
			// No texture yet — show a placeholder
			ImGui::PushStyleColor(ImGuiCol_Text, UiTheme::GetPalette().TextMuted);
			ImGui::TextUnformatted("Initializing viewport...");
			ImGui::PopStyleColor();
		}
	}
}

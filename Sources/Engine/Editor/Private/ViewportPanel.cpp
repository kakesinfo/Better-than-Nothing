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
#include <Editor/EditorLoadingSnapshot.hpp>
#include <Editor/UiTheme.hpp>
#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace BetterThanNothing
{
	ViewportPanel::ViewportPanel(Editor* editor) : Panel("Viewport"), m_editor(editor) {}

	void ViewportPanel::OnRender(Scene* scene)
	{
		(void)scene;

		if (!m_editor)
			return;

		// Top accent line (issue #60 A2)
		UiTheme::DrawWindowTopAccent();

		const ImVec2   contentSize = ImGui::GetContentRegionAvail();
		const uint32_t width = static_cast<uint32_t>(contentSize.x > 0.0f ? contentSize.x : 0.0f);
		const uint32_t height = static_cast<uint32_t>(contentSize.y > 0.0f ? contentSize.y : 0.0f);

		// Report content size to the Editor so the Renderer can resize the
		// offscreen target on the next frame (issue #60 C3).
		m_editor->ReportViewportContentSize(width, height);

		// Report hover/focus state for input routing (issue #60 C5).
		const bool hovered = ImGui::IsWindowHovered();
		const bool focused = ImGui::IsWindowFocused();
		m_editor->ReportViewportHoverState(hovered, focused);

		const EditorLoadingSnapshot& loading = m_editor->GetActiveUiLoadingSnapshot();
		if (loading.active)
		{
			const auto& palette = UiTheme::GetPalette();
			const auto& fonts = UiTheme::GetFonts();
			const float barWidth = std::clamp(contentSize.x * 0.55f, 180.0f, 480.0f);
			const float startY = ImGui::GetCursorPosY() + std::max(0.0f, (contentSize.y - 96.0f) * 0.5f);
			ImGui::SetCursorPosY(startY);

			const char* title = "BETTER THAN NOTHING";
			if (fonts.Heading)
				ImGui::PushFont(fonts.Heading);
			const float titleW = ImGui::CalcTextSize(title).x;
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (contentSize.x - titleW) * 0.5f));
			ImGui::PushStyleColor(ImGuiCol_Text, palette.TextPrimary);
			ImGui::TextUnformatted(title);
			ImGui::PopStyleColor();
			if (fonts.Heading)
				ImGui::PopFont();

			ImGui::Spacing();

			const char* stepText = loading.stepLabel.empty() ? "Initializing..." : loading.stepLabel.c_str();
			const float stepW = ImGui::CalcTextSize(stepText).x;
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (contentSize.x - stepW) * 0.5f));
			ImGui::PushStyleColor(ImGuiCol_Text, palette.Accent);
			ImGui::TextUnformatted(stepText);
			ImGui::PopStyleColor();

			ImGui::Spacing();

			char		overlay[32];
			const float clampedProgress = std::clamp(loading.progress, 0.0f, 1.0f);
			std::snprintf(overlay, sizeof(overlay), "%.0f%%", clampedProgress * 100.0f);
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (contentSize.x - barWidth) * 0.5f));
			UiTheme::ModernProgressBar(clampedProgress, ImVec2(barWidth, 24.0f), overlay);

			if (!loading.detailLabel.empty())
			{
				ImGui::Spacing();
				if (fonts.Small)
					ImGui::PushFont(fonts.Small);
				const float detailW = ImGui::CalcTextSize(loading.detailLabel.c_str()).x;
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (contentSize.x - detailW) * 0.5f));
				ImGui::PushStyleColor(ImGuiCol_Text, palette.TextMuted);
				ImGui::TextUnformatted(loading.detailLabel.c_str());
				ImGui::PopStyleColor();
				if (fonts.Small)
					ImGui::PopFont();
			}
			return;
		}

		if (m_editor->HasViewportTexture() && width > 0 && height > 0)
		{
			const auto [texWidth, texHeight] = m_editor->GetViewportTextureSize();
			if (texWidth > 0 && texHeight > 0)
			{
				// The offscreen target is sized from this panel's content region
				// (reported last frame), so the texture aspect ratio matches the
				// content region by construction. Draw at full content size —
				// any 1-frame mismatch during resize is a brief stretch, which
				// is preferable to complex crop/letterbox logic.
				ImGui::Image(m_editor->GetViewportTextureId(), contentSize);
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

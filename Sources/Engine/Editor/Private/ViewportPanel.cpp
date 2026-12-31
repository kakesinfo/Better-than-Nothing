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

#include <Common/RenderSettings.hpp>
#include <Editor/Editor.hpp>
#include <Editor/EditorLoadingSnapshot.hpp>
#include <Editor/UiTheme.hpp>
#include <Math/Matrix4.hpp>
#include <Scene/System/WindSystem.hpp>
#include <algorithm>
#include <cmath>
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
				const ImVec2 imgMin = ImGui::GetCursorScreenPos();
				ImGui::Image(m_editor->GetViewportTextureId(), contentSize);

				// In-world 3D wind vector field visualization (issue #92).
				const auto&				   settings = RenderSettings::Get();
				const EditorSceneSnapshot* snapshot = m_editor->GetActiveUiSceneSnapshot();
				if (settings.debugShowWindVectors && snapshot && snapshot->hasCameraMatrices && snapshot->wind.has_value())
				{
					const float	  aspect = static_cast<float>(width) / static_cast<float>(height);
					const Matrix4 proj = Matrix4::Perspective(snapshot->cameraFov, aspect, snapshot->cameraNearPlane, snapshot->cameraFarPlane);
					const Matrix4 viewProj = proj * snapshot->cameraViewMatrix;

					auto projectToScreen = [&](const Vector3& worldPos, ImVec2& outScreen) -> bool {
						const glm::vec4 clip = viewProj.Value() * glm::vec4(worldPos.GetX(), worldPos.GetY(), worldPos.GetZ(), 1.0f);
						if (clip.w <= 1e-4f)
							return false;
						const float ndcX = clip.x / clip.w;
						const float ndcY = clip.y / clip.w;
						if (ndcX < -1.2f || ndcX > 1.2f || ndcY < -1.2f || ndcY > 1.2f)
							return false;
						outScreen.x = imgMin.x + (ndcX * 0.5f + 0.5f) * contentSize.x;
						outScreen.y = imgMin.y + (ndcY * 0.5f + 0.5f) * contentSize.y;
						return true;
					};

					const WindStateSnapshot windSnap = WindSystem::ExtractSnapshot(*snapshot->wind);
					const float				extent = std::clamp(settings.debugWindGridExtentM, 8.0f, 64.0f);
					constexpr float			kSpacing = 6.0f;
					const float				camX = std::floor(snapshot->cameraWorldPosition.GetX() / kSpacing) * kSpacing;
					const float				camZ = std::floor(snapshot->cameraWorldPosition.GetZ() / kSpacing) * kSpacing;
					const float				baseY = std::max(0.5f, snapshot->cameraWorldPosition.GetY() - 6.0f);

					ImDrawList* drawList = ImGui::GetWindowDrawList();
					drawList->PushClipRect(imgMin, ImVec2(imgMin.x + contentSize.x, imgMin.y + contentSize.y), true);

					for (float gz = -extent; gz <= extent; gz += kSpacing)
					{
						for (float gx = -extent; gx <= extent; gx += kSpacing)
						{
							const Vector3 pos(camX + gx, baseY, camZ + gz);
							const Vector3 vel = WindSystem::SampleWind(windSnap, pos);
							const float	  mag = vel.Magnitude();
							const Vector3 tip = pos + vel * 0.25f;

							ImVec2 p0{}, p1{};
							if (!projectToScreen(pos, p0) || !projectToScreen(tip, p1))
								continue;

							ImU32 col = IM_COL32(255, 255, 255, 220);
							if (settings.debugWindVectorColorMode == 0)
							{
								const float t = std::clamp(mag / 20.0f, 0.0f, 1.0f);
								const int	r = static_cast<int>(std::clamp(t * 2.0f, 0.0f, 1.0f) * 255.0f);
								const int	g = static_cast<int>(std::clamp(1.0f - std::abs(t - 0.5f) * 2.0f, 0.0f, 1.0f) * 255.0f);
								const int	b = static_cast<int>(std::clamp((1.0f - t) * 2.0f, 0.0f, 1.0f) * 255.0f);
								col = IM_COL32(r, g, b, 215);
							}
							else
							{
								const int r = static_cast<int>(std::clamp((vel.GetX() / 20.0f) * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f);
								const int g = static_cast<int>(std::clamp((vel.GetY() / 20.0f) * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f);
								const int b = static_cast<int>(std::clamp((vel.GetZ() / 20.0f) * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f);
								col = IM_COL32(r, g, b, 225);
							}

							drawList->AddLine(p0, p1, col, 1.8f);
							drawList->AddCircleFilled(p0, 2.0f, col);
							const float dx = p1.x - p0.x;
							const float dy = p1.y - p0.y;
							const float len = std::hypot(dx, dy);
							if (len > 4.0f)
							{
								const float ux = dx / len;
								const float uy = dy / len;
								const float head = std::min(6.0f, len * 0.4f);
								const ImVec2 left(p1.x - ux * head - uy * (head * 0.5f), p1.y - uy * head + ux * (head * 0.5f));
								const ImVec2 right(p1.x - ux * head + uy * (head * 0.5f), p1.y - uy * head - ux * (head * 0.5f));
								drawList->AddTriangleFilled(p1, left, right, col);
							}
						}
					}

					drawList->PopClipRect();
				}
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

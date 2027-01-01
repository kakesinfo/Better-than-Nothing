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

#define IMGUI_IMPL_VULKAN_HAS_DYNAMIC_RENDERING

#include "Editor/PerfPanel.hpp"

#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <Editor/Panel.hpp>
#include <Editor/UiTheme.hpp>
#include <Scene/Scene.hpp>
#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace BetterThanNothing
{
	PerfPanel::PerfPanel() : Panel("Performance Metrics") {}

	void PerfPanel::OnRender(Scene* scene)
	{
		(void)scene;

		m_updateTimer += ImGui::GetIO().DeltaTime;
		if (m_updateTimer > 0.1f)
		{
			m_cachedMetrics = Metrics::GetLastFrameMetrics();
			m_updateTimer = 0.0f;
		}

		const auto& palette = UiTheme::GetPalette();
		const auto& settings = RenderSettings::Get();

		// --- Header badges ---
		char fpsLabel[32];
		std::snprintf(fpsLabel, sizeof(fpsLabel), "%d FPS", m_cachedMetrics.smoothedFps);
		UiTheme::BadgeAuto(fpsLabel, static_cast<float>(m_cachedMetrics.smoothedFps), 55.0f, 30.0f, true);

		ImGui::SameLine();

		char frameTimeLabel[32];
		std::snprintf(frameTimeLabel, sizeof(frameTimeLabel), "%.2f ms", m_cachedMetrics.frameTime);
		UiTheme::BadgeAuto(frameTimeLabel, m_cachedMetrics.frameTime, 16.6f, 33.3f, false);

		ImGui::Spacing();

		// --- Metric cards row ---
		char fpsValue[16], drawsValue[16], lightsValue[16];
		std::snprintf(fpsValue, sizeof(fpsValue), "%d", m_cachedMetrics.smoothedFps);
		std::snprintf(drawsValue, sizeof(drawsValue), "%u", m_cachedMetrics.drawCalls);
		std::snprintf(lightsValue, sizeof(lightsValue), "%u", m_cachedMetrics.pointLights);

		const float	 cardWidth = (ImGui::GetContentRegionAvail().x - 20.0f) / 3.0f;
		const ImVec2 cardSize = ImVec2(cardWidth, 60.0f);

		UiTheme::MetricCard("FPS", fpsValue, palette.Accent, cardSize);
		ImGui::SameLine();
		UiTheme::MetricCard("Draw Calls", drawsValue, palette.Success, cardSize);
		ImGui::SameLine();
		UiTheme::MetricCard("Lights", lightsValue, palette.Amber, cardSize);

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		// --- Two-column layout for detailed metrics (issue #121) ---
		if (ImGui::BeginTable("##PerfColumns", 2, ImGuiTableFlags_SizingStretchSame))
		{
			ImGui::TableNextRow();

			// === Left column ===
			ImGui::TableNextColumn();

			UiTheme::SectionHeader("FRAME");
			ImGui::Text("Frame Time: %.3f ms", m_cachedMetrics.frameTime);
			ImGui::Text("Draw Calls: %u (culled: %u)", m_cachedMetrics.drawCalls, m_cachedMetrics.culledDrawCalls);
			ImGui::Text("Culled Lights: %u", m_cachedMetrics.culledLights);
			ImGui::TextDisabled("Vertices: %u", m_cachedMetrics.verticesRendered);
			ImGui::TextDisabled("Total draws: %llu", static_cast<unsigned long long>(m_cachedMetrics.totalDrawCalls));

			if (settings.enableGPUCulling)
			{
				ImGui::Spacing();
				UiTheme::SectionHeader("GPU CULLING");

				const uint32_t submitted = m_cachedMetrics.gpuCullSubmitted;
				const uint32_t visible = m_cachedMetrics.gpuCullVisible;
				const uint32_t frustumCulled = m_cachedMetrics.gpuCullFrustumCulled;
				const uint32_t occlusionCulled = m_cachedMetrics.gpuCullOcclusionCulled;
				const float	   invSubmitted = submitted > 0u ? (100.0f / static_cast<float>(submitted)) : 0.0f;

				ImGui::Text("Submitted: %u", submitted);
				ImGui::Text("Visible: %u (%.1f%%)", visible, static_cast<float>(visible) * invSubmitted);
				ImGui::Text("Frustum: %u (%.1f%%)", frustumCulled, static_cast<float>(frustumCulled) * invSubmitted);
				ImGui::Text("Occlusion: %u (%.1f%%)", occlusionCulled, static_cast<float>(occlusionCulled) * invSubmitted);
				ImGui::Text("Setup: %.3f ms", m_cachedMetrics.gpuCullTimeMs);
				if (settings.validateGPUCulling)
				{
					const ImVec4 col = m_cachedMetrics.gpuCullValidationMismatches > 0u ? palette.Danger : palette.Success;
					ImGui::TextColored(col, "Mismatches: %u", m_cachedMetrics.gpuCullValidationMismatches);
				}
			}

			// === Right column ===
			ImGui::TableNextColumn();

			UiTheme::SectionHeader("CLOUDS & ATMOSPHERE");
			static constexpr const char* kCloudPresetLabels[] = {"Low", "Medium", "High"};
			const uint32_t				 presetIdx = std::min(m_cachedMetrics.cloudQualityPreset, 2u);
			ImGui::Text("Preset: %s", kCloudPresetLabels[presetIdx]);
			ImGui::Text("Max Steps: %u", m_cachedMetrics.cloudMaxSteps);
			ImGui::Text("Shadow Map: %ux%u", m_cachedMetrics.cloudShadowMapRes, m_cachedMetrics.cloudShadowMapRes);
			ImGui::Text("Froxel AP: %s", m_cachedMetrics.froxelAPActive ? "ON" : "OFF");

			ImGui::Spacing();
			UiTheme::SectionHeader("TESSELLATION");
			const char*	   tessStatus = !settings.tessellationSupported ? "UNSUPPORTED" : (settings.enableTessellation ? "ON" : "OFF");
			const uint32_t baseTris = m_cachedMetrics.tessBaseTriangles;
			const uint32_t subTris = m_cachedMetrics.tessSubdividedTriangles;
			const float	   ratio = baseTris > 0u ? (static_cast<float>(subTris) / static_cast<float>(baseTris)) : 1.0f;
			ImGui::Text("Status: %s", tessStatus);
			ImGui::Text("Chunks: %u terrain, %u water", m_cachedMetrics.tessTerrainChunks, m_cachedMetrics.tessWaterChunks);
			ImGui::Text("Tris: %u -> %u (%.2fx)", baseTris, subTris, ratio);

			ImGui::EndTable();
		}
	}
}

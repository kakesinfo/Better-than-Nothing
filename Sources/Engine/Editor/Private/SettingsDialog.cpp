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

#include <Common/RenderSettings.hpp>
#include <Editor/SettingsDialog.hpp>
#include <Editor/UiTheme.hpp>
#include <algorithm>
#include <cmath>
#include <imgui.h>

namespace BetterThanNothing
{
	const char* SettingsDialog::GetSectionName(const ESettingsSection section)
	{
		static constexpr const char* kSectionNames[] = {
			"Debug View",  "Performance",  "Simulation",		 "Post-Processing",		 "Light Tiling",
			"GPU Culling", "Tessellation", "Ray-Traced Shadows", "Screen-Space Shadows", "Ambient Occlusion",
		};
		const int idx = static_cast<int>(section);
		if (idx >= 0 && idx < IM_ARRAYSIZE(kSectionNames))
			return kSectionNames[idx];
		return "Unknown";
	}

	void SettingsDialog::Render(RenderSettingsData& settings)
	{
		// OpenPopup must be called exactly once when the dialog is triggered,
		// not every frame.
		if (m_openRequest)
		{
			ImGui::OpenPopup("Render Settings");
			m_openRequest = false;
			m_visible = true;
		}

		if (!m_visible)
			return;

		const auto& palette = UiTheme::GetPalette();

		const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
		ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(700.0f, 500.0f), ImGuiCond_Appearing);

		bool	   popupOpen = true;
		const bool beginResult = ImGui::BeginPopupModal("Render Settings", &popupOpen, ImGuiWindowFlags_NoResize);
		if (beginResult)
		{
			UiTheme::DrawWindowTopAccent();

			// Reserve space at the bottom for the footer (separator + Close button).
			const float footerHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 3.0f;

			// --- Left pane: section list ---
			constexpr float kLeftPaneWidth = 180.0f;
			if (ImGui::BeginChild("##SectionList", ImVec2(kLeftPaneWidth, -footerHeight), ImGuiChildFlags_Borders))
			{
				UiTheme::SectionHeader("SECTIONS");
				for (int i = 0; i < GetSectionCount(); ++i)
				{
					const auto	section = static_cast<ESettingsSection>(i);
					const char* name = GetSectionName(section);
					const bool	isSelected = (m_activeSection == section);
					if (isSelected)
						ImGui::PushStyleColor(ImGuiCol_Text, palette.Accent);
					if (ImGui::Selectable(name, isSelected))
						m_activeSection = section;
					if (isSelected)
						ImGui::PopStyleColor();
				}
			}
			ImGui::EndChild();

			ImGui::SameLine();

			// --- Right pane: section content ---
			if (ImGui::BeginChild("##SectionContent", ImVec2(0.0f, -footerHeight), ImGuiChildFlags_Borders))
			{
				UiTheme::SectionHeader(GetSectionName(m_activeSection));
				ImGui::Spacing();
				RenderSectionContent(m_activeSection, settings);
			}
			ImGui::EndChild();

			ImGui::Separator();
			if (UiTheme::PrimaryButton("Close"))
			{
				popupOpen = false;
				ImGui::CloseCurrentPopup();
			}

			ImGui::EndPopup();
		}

		// If BeginPopupModal returned false, the popup was closed externally
		// (not via the X button or Close button). Reset m_visible in that case.
		if (!beginResult || !popupOpen)
			m_visible = false;
	}

	void SettingsDialog::RenderSectionContent(const ESettingsSection section, RenderSettingsData& settings)
	{
		switch (section)
		{
			case ESettingsSection::DebugView: {
				static constexpr const char* kDebugViewNames[] = {
					"Final",
					"Albedo",
					"Octahedral Normal",
					"Metallic",
					"Roughness",
					"Motion Vectors",
					"RT Shadows (FFX)",
					"Ambient Occlusion",
					"Diffuse Irradiance",
					"Depth",
					"Screen Space Shadows (Bend)",
					"Cloud Transmittance",
					"Light Tile Heatmap",
					"Hi-Z Pyramid",
					"Aerial Perspective Froxels",
					"Cloud Density",
					"Cloud Step Count",
					"Cloud Shadow Map",
					"Cloud Weather Map",
					"Cloud Tile Cost Heatmap",
					"Wind Field Slice (RGB)",
					"Wind Field Magnitude",
				};
				int debugViewIdx = static_cast<int>(settings.debugView);
				if (UiTheme::LabelCombo("View Mode", &debugViewIdx, kDebugViewNames, IM_ARRAYSIZE(kDebugViewNames)))
					settings.debugView = static_cast<EDebugViewMode>(debugViewIdx);
				break;
			}

			case ESettingsSection::Performance: {
				static constexpr const char* kFpsLabels[] = {"VSync Only", "30 FPS", "60 FPS", "90 FPS", "120 FPS"};
				static constexpr int		 kFpsValues[] = {0, 30, 60, 90, 120};
				int							 fpsIdx = 2;
				for (int i = 0; i < IM_ARRAYSIZE(kFpsValues); ++i)
				{
					if (settings.targetFps == kFpsValues[i])
					{
						fpsIdx = i;
						break;
					}
				}
				if (UiTheme::LabelCombo("FPS Limit", &fpsIdx, kFpsLabels, IM_ARRAYSIZE(kFpsLabels)))
					settings.targetFps = kFpsValues[fpsIdx];
				break;
			}

			case ESettingsSection::Simulation: {
				static constexpr const char* kSimRateLabels[] = {"30 Hz", "60 Hz", "120 Hz", "Custom"};
				static constexpr float		 kSimDtValues[] = {1.0f / 30.0f, 1.0f / 60.0f, 1.0f / 120.0f};
				int							 simRateIdx = 3;
				for (int i = 0; i < IM_ARRAYSIZE(kSimDtValues); ++i)
				{
					if (std::abs(settings.fixedDeltaTime - kSimDtValues[i]) < 1e-4f)
					{
						simRateIdx = i;
						break;
					}
				}
				if (UiTheme::LabelCombo("Fixed Timestep", &simRateIdx, kSimRateLabels, IM_ARRAYSIZE(kSimRateLabels)))
				{
					if (simRateIdx < IM_ARRAYSIZE(kSimDtValues))
						settings.fixedDeltaTime = kSimDtValues[simRateIdx];
				}
				UiTheme::LabelSliderInt("Max Substeps", &settings.maxSimulationSubsteps, 1, 64, "%d");
				UiTheme::LabelToggle("Render Interpolation", &settings.enableRenderInterpolation);
				break;
			}

			case ESettingsSection::PostProcessing: {
				static constexpr const char* kToneMapNames[] = {"AgX", "ACES", "Reinhard"};
				int							 toneMapIdx = static_cast<int>(settings.toneMapMode);
				if (UiTheme::LabelCombo("Tone Map", &toneMapIdx, kToneMapNames, IM_ARRAYSIZE(kToneMapNames)))
					settings.toneMapMode = static_cast<EToneMapMode>(toneMapIdx);

				UiTheme::LabelToggle("TAA", &settings.enableTAA);
				if (settings.enableTAA)
					UiTheme::LabelSliderFloat("TAA Blend", &settings.taaBlendFactor, 0.02f, 0.5f, "%.2f");

				UiTheme::LabelToggle("Bloom", &settings.enableBloom);
				if (settings.enableBloom)
				{
					UiTheme::LabelSliderFloat("Bloom Threshold", &settings.bloomThreshold, 0.0f, 10.0f, "%.2f");
					UiTheme::LabelSliderFloat("Bloom Intensity", &settings.bloomIntensity, 0.0f, 2.0f, "%.3f");
				}
				UiTheme::LabelSliderFloat("Emissive Intensity", &settings.emissiveIntensity, 0.0f, 50000.0f, "%.0f", 180.0f, ImGuiSliderFlags_Logarithmic);

				UiTheme::LabelToggle("RCAS Sharpening", &settings.fsrEnableSharpening);
				if (settings.fsrEnableSharpening)
					UiTheme::LabelSliderFloat("Sharpness", &settings.fsrSharpness, 0.0f, 2.0f, "%.2f");
				break;
			}

			case ESettingsSection::LightTiling: {
				UiTheme::LabelToggle("Clustered Culling", &settings.enableLightTiling);
				UiTheme::LabelSliderInt("Max Point Lights", &settings.maxPointLights, 64, 16384, "%d", 180.0f, ImGuiSliderFlags_Logarithmic);
				break;
			}

			case ESettingsSection::GPUCulling: {
				UiTheme::LabelToggle("GPU Culling", &settings.enableGPUCulling);
				if (settings.enableGPUCulling)
				{
					UiTheme::LabelToggle("Hi-Z Occlusion", &settings.enableHiZOcclusion);
					UiTheme::LabelToggle("Freeze Culling", &settings.freezeCulling);
					UiTheme::LabelToggle("Show Culled (Flat)", &settings.debugShowCulled);
					UiTheme::LabelToggle("Validate vs CPU", &settings.validateGPUCulling);
					UiTheme::LabelSliderFloat("Hi-Z Depth Bias", &settings.hiZDepthBias, 0.0f, 0.001f, "%.6f", 180.0f, ImGuiSliderFlags_Logarithmic);
					UiTheme::LabelSliderInt("Hi-Z Debug Mip", &settings.hiZDebugMip, 0, 11, "%d");
				}
				break;
			}

			case ESettingsSection::Tessellation: {
				if (settings.tessellationSupported)
				{
					UiTheme::LabelToggle("Hardware Tessellation", &settings.enableTessellation);
					if (settings.enableTessellation)
					{
						if (UiTheme::LabelSliderFloat("Min Distance", &settings.tessMinDistance, 2.0f, 200.0f, "%.0f m"))
							settings.tessMaxDistance = std::max(settings.tessMaxDistance, settings.tessMinDistance + 5.0f);
						if (UiTheme::LabelSliderFloat("Max Distance", &settings.tessMaxDistance, 20.0f, 1500.0f, "%.0f m"))
							settings.tessMinDistance = std::min(settings.tessMinDistance, settings.tessMaxDistance - 5.0f);
						UiTheme::LabelSliderFloat("Terrain Max Factor", &settings.tessMaxFactor, 1.0f, 32.0f, "%.1fx");
						UiTheme::LabelSliderFloat("Water Max Factor", &settings.waterTessMaxFactor, 1.0f, 16.0f, "%.1fx");
					}
				}
				else
				{
					ImGui::TextDisabled("HW Tessellation: unsupported");
				}
				break;
			}

			case ESettingsSection::RayTracedShadows: {
				if (settings.rtSupported)
				{
					UiTheme::LabelToggle("RT Shadows", &settings.enableRTShadows);
					if (settings.enableRTShadows)
						UiTheme::LabelSliderFloat("Sun Radius", &settings.sunAngularRadius, 0.0f, 0.06f, "%.3f");
					UiTheme::LabelToggle("RT Light Shadows", &settings.enableRTLightShadows);
					UiTheme::LabelToggle("Exclude Heavy Meshes", &settings.excludeHeavyMeshesFromRT);
					if (settings.excludeHeavyMeshesFromRT)
						UiTheme::LabelSliderInt("Heavy Mesh Threshold", &settings.rtHeavyMeshTriangleThreshold, 100000, 20000000, "%d", 180.0f, ImGuiSliderFlags_Logarithmic);
				}
				else
				{
					ImGui::TextDisabled("HW Ray Query: unsupported");
				}
				break;
			}

			case ESettingsSection::ScreenSpaceShadows: {
				UiTheme::LabelToggle("Bend SSS", &settings.enableScreenSpaceShadows);
				if (settings.enableScreenSpaceShadows)
				{
					UiTheme::LabelSliderFloat("Thickness", &settings.sssSurfaceThickness, 0.0005f, 0.05f, "%.4f");
					UiTheme::LabelSliderFloat("Bilinear Thresh", &settings.sssBilinearThreshold, 0.001f, 0.1f, "%.3f");
					UiTheme::LabelSliderFloat("Contrast", &settings.sssShadowContrast, 1.0f, 8.0f, "%.2f");
					UiTheme::LabelToggle("Ignore Edge Pixels", &settings.sssIgnoreEdgePixels);
					UiTheme::LabelToggle("Bilinear Offset Mode", &settings.sssBilinearOffsetMode);
					UiTheme::LabelToggle("Early Out", &settings.sssUseEarlyOut);
					static constexpr const char* kSssDebugNames[] = {"None", "Edge Mask", "Thread Index", "Wave Index"};
					UiTheme::LabelCombo("SSS Debug", &settings.sssDebugMode, kSssDebugNames, IM_ARRAYSIZE(kSssDebugNames));
				}
				break;
			}

			case ESettingsSection::AmbientOcclusion: {
				static constexpr const char* kAoModeNames[] = {"Off", "GTAO (Screen-Space)", "RTAO (Ray Query)"};
				int							 aoModeIdx = static_cast<int>(settings.aoMode);
				if (UiTheme::LabelCombo("AO Mode", &aoModeIdx, kAoModeNames, settings.rtSupported ? 3 : 2))
					settings.aoMode = static_cast<EAOMode>(aoModeIdx);
				if (settings.aoMode != EAOMode::Off)
				{
					UiTheme::LabelSliderFloat("AO Radius", &settings.aoRadius, 0.1f, 5.0f, "%.2f m");
					UiTheme::LabelSliderFloat("AO Strength", &settings.aoStrength, 0.1f, 3.0f, "%.2f");
				}
				break;
			}

			case ESettingsSection::Count:
				break;
		}
	}
}

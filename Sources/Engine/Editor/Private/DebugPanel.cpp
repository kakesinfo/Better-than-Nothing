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

#define IMGUI_IMPL_VULKAN_HAS_DYNAMIC_RENDERING

#include <Common/Metrics.hpp>
#include <Common/RenderSettings.hpp>
#include <Editor/DebugPanel.hpp>
#include <Editor/Panel.hpp>
#include <Editor/UiTheme.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <imgui.h>

namespace BetterThanNothing
{
	DebugPanel::DebugPanel() : Panel("Render Controls")
	{
	}

	void DebugPanel::OnRender(Scene* scene)
	{
		m_updateTimer += ImGui::GetIO().DeltaTime;
		if (m_updateTimer > 0.1f)
		{
			m_cachedMetrics = Metrics::GetLastFrameMetrics();
			m_updateTimer = 0.0f;
		}

		auto& settings = RenderSettings::Get();

		// Top accent line (issue #60 A2)
		UiTheme::DrawWindowTopAccent();

		// Compact header: FPS + metrics as badges (issue #60 A3)
		char fpsBadge[32], drawsBadge[32], lightsBadge[32];
		std::snprintf(fpsBadge, sizeof(fpsBadge), "%d FPS", m_cachedMetrics.fps);
		std::snprintf(drawsBadge, sizeof(drawsBadge), "%u draws", m_cachedMetrics.drawCalls);
		std::snprintf(lightsBadge, sizeof(lightsBadge), "%u lights", m_cachedMetrics.pointLights);
		UiTheme::BadgeAuto(fpsBadge, static_cast<float>(m_cachedMetrics.fps), 55.0f, 30.0f, true);
		ImGui::SameLine();
		UiTheme::Badge(drawsBadge, UiTheme::GetPalette().TextSecondary);
		ImGui::SameLine();
		UiTheme::Badge(lightsBadge, UiTheme::GetPalette().TextSecondary);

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
		};
		int debugViewIdx = static_cast<int>(settings.debugView);
		if (ImGui::Combo("Debug View", &debugViewIdx, kDebugViewNames, IM_ARRAYSIZE(kDebugViewNames)))
			settings.debugView = static_cast<EDebugViewMode>(debugViewIdx);

		ImGui::Spacing();

		if (ImGui::BeginTabBar("RenderControlTabs", ImGuiTabBarFlags_FittingPolicyScroll))
		{
			// --- Tab 1: General & Post-FX ---
			if (ImGui::BeginTabItem("General"))
			{
				UiTheme::SectionHeader("Performance");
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
				if (ImGui::Combo("FPS Limit", &fpsIdx, kFpsLabels, IM_ARRAYSIZE(kFpsLabels)))
					settings.targetFps = kFpsValues[fpsIdx];

				ImGui::TextDisabled("Vertices: %u | Total draws: %llu",
									m_cachedMetrics.verticesRendered,
									static_cast<unsigned long long>(m_cachedMetrics.totalDrawCalls));
				ImGui::TextDisabled("Frame count: %u | VSync: MAILBOX", m_cachedMetrics.frameCount);

				UiTheme::SectionHeader("Post-Processing");
				static constexpr const char* kToneMapNames[] = {"AgX", "ACES", "Reinhard"};
				int							 toneMapIdx = static_cast<int>(settings.toneMapMode);
				if (ImGui::Combo("Tone Map", &toneMapIdx, kToneMapNames, IM_ARRAYSIZE(kToneMapNames)))
					settings.toneMapMode = static_cast<EToneMapMode>(toneMapIdx);

				UiTheme::ToggleSwitch("Enable TAA", &settings.enableTAA);
				if (settings.enableTAA)
					ImGui::SliderFloat("TAA Blend", &settings.taaBlendFactor, 0.02f, 0.5f, "%.2f");

				UiTheme::ToggleSwitch("Light Tiling (clustered cull)", &settings.enableLightTiling);
				ImGui::SliderInt("Max Point Lights", &settings.maxPointLights, 64, 16384, "%d", ImGuiSliderFlags_Logarithmic);
				ImGui::Checkbox("Exclude Heavy Meshes from RT", &settings.excludeHeavyMeshesFromRT);
				if (settings.excludeHeavyMeshesFromRT)
					ImGui::SliderInt("RT Heavy Mesh Threshold (tris)", &settings.rtHeavyMeshTriangleThreshold, 100000, 20000000, "%d", ImGuiSliderFlags_Logarithmic);

				UiTheme::SectionHeader("Emissive & Bloom");
				UiTheme::ToggleSwitch("Enable Bloom", &settings.enableBloom);
				if (settings.enableBloom)
				{
					ImGui::SliderFloat("Bloom Threshold", &settings.bloomThreshold, 0.0f, 10.0f, "%.2f");
					ImGui::SliderFloat("Bloom Intensity", &settings.bloomIntensity, 0.0f, 2.0f, "%.3f");
				}
				ImGui::SliderFloat("Emissive Intensity", &settings.emissiveIntensity, 0.0f, 50000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);

				UiTheme::SectionHeader("Native RCAS Sharpening");
				UiTheme::ToggleSwitch("Enable Sharpening", &settings.fsrEnableSharpening);
				if (settings.fsrEnableSharpening)
					ImGui::SliderFloat("Sharpness", &settings.fsrSharpness, 0.0f, 2.0f, "%.2f");

				ImGui::EndTabItem();
			}

			// --- Tab 2: Physical Camera ---
			if (ImGui::BeginTabItem("Camera"))
			{
				ImGui::Text("Pos: x=%.1f y=%.1f z=%.1f", m_cachedMetrics.cameraX, m_cachedMetrics.cameraY, m_cachedMetrics.cameraZ);
				if (scene && scene->HasCamera())
				{
					CameraComponent* cam = scene->GetCamera().TryGetComponent<CameraComponent>();
					if (cam)
					{
						float aperture = cam->aperture;
						float shutterDenom = 1.0f / cam->shutterSpeed;
						float iso = cam->iso;
						float evComp = cam->evCompensation;

						bool exposureChanged = false;
						exposureChanged |= ImGui::SliderFloat("Aperture", &aperture, 1.4f, 22.0f, "f/%.1f");
						exposureChanged |= ImGui::SliderFloat("Shutter", &shutterDenom, 1.0f, 4000.0f, "1/%.0f s", ImGuiSliderFlags_Logarithmic);
						exposureChanged |= ImGui::SliderFloat("ISO", &iso, 50.0f, 6400.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
						exposureChanged |= ImGui::SliderFloat("EV Comp", &evComp, -5.0f, 5.0f, "%+.2f EV");
						if (exposureChanged)
							cam->SetPhysicalExposure(aperture, 1.0f / shutterDenom, iso, evComp);

						ImGui::TextDisabled("EV100: %.2f  (Pre-Exp: %.2e)", cam->GetEV100(), cam->GetExposure());

						UiTheme::SectionHeader("Presets");
						if (ImGui::SmallButton("Sunny 16"))
							cam->SetPhysicalExposure(16.0f, 1.0f / 125.0f, 100.0f, 0.0f);
						ImGui::SameLine();
						if (ImGui::SmallButton("Courtyard"))
							cam->SetPhysicalExposure(11.0f, 1.0f / 125.0f, 100.0f, 0.0f);
						ImGui::SameLine();
						if (ImGui::SmallButton("Indoor"))
							cam->SetPhysicalExposure(2.8f, 1.0f / 60.0f, 400.0f, 0.0f);
					}
				}

				ImGui::EndTabItem();
			}

			// --- Tab 3: Sky & Atmosphere ---
			if (ImGui::BeginTabItem("Sky"))
			{
				UiTheme::SectionHeader("Sun");
				if (scene)
				{
					if (auto dirView = scene->GetView<DirectionalLightComponent>(); dirView.begin() != dirView.end())
					{
						auto&			dirLight = dirView.get<DirectionalLightComponent>(*dirView.begin());
						const Vector3	sunDir = (dirLight.direction * -1.0f).Normalized();
						constexpr float kRadToDeg = 180.0f / 3.14159265359f;
						constexpr float kDegToRad = 3.14159265359f / 180.0f;

						float elevationDeg = std::asin(std::clamp(sunDir.GetY(), -1.0f, 1.0f)) * kRadToDeg;
						float azimuthDeg = std::atan2(sunDir.GetZ(), sunDir.GetX()) * kRadToDeg;
						if (azimuthDeg < 0.0f)
							azimuthDeg += 360.0f;

						bool sunChanged = false;
						sunChanged |= ImGui::SliderFloat("Elevation", &elevationDeg, -5.0f, 89.0f, "%.1f deg");
						sunChanged |= ImGui::SliderFloat("Azimuth", &azimuthDeg, 0.0f, 360.0f, "%.1f deg");
						if (sunChanged)
						{
							const float	  elevRad = elevationDeg * kDegToRad;
							const float	  azimRad = azimuthDeg * kDegToRad;
							const Vector3 newSunDir(
								std::cos(elevRad) * std::cos(azimRad),
								std::sin(elevRad),
								std::cos(elevRad) * std::sin(azimRad)
							);
							dirLight.direction = (newSunDir * -1.0f).Normalized();
						}
					}
				}

				UiTheme::SectionHeader("Hillaire Atmosphere & IBL");
				// Weather presets drive: skyLuminanceNits, irradianceIntensity,
				// atmosphereMieAnisotropy, atmosphereMultiScatteringFactor,
				// atmosphereDensityScale. Disable those sliders when a preset
				// is active to avoid fighting the transition system.
				// (Altitude is NOT preset-driven and stays editable.)
				const bool atmoPresetActive = settings.weatherPreset != EWeatherPreset::Custom;
				if (atmoPresetActive)
					ImGui::BeginDisabled(true);
				ImGui::SliderFloat("Sky Luminance", &settings.skyLuminanceNits, 1000.0f, 15000.0f, "%.0f nits");
				ImGui::SliderFloat("Irradiance Scale", &settings.irradianceIntensity, 0.0f, 3.0f, "%.2f");
				if (atmoPresetActive)
					ImGui::EndDisabled();
				ImGui::SliderFloat("Altitude", &settings.atmosphereAltitudeKm, 0.01f, 80.0f, "%.2f km", ImGuiSliderFlags_Logarithmic);
				if (atmoPresetActive)
					ImGui::BeginDisabled(true);
				ImGui::SliderFloat("Mie Anisotropy", &settings.atmosphereMieAnisotropy, 0.0f, 0.95f, "%.2f");
				ImGui::SliderFloat("Multi-Scatter", &settings.atmosphereMultiScatteringFactor, 0.0f, 2.0f, "%.2f");
				ImGui::SliderFloat("Atmo Density", &settings.atmosphereDensityScale, 0.1f, 3.0f, "%.2f");
				if (atmoPresetActive)
					ImGui::EndDisabled();

				UiTheme::SectionHeader("Weather Presets (issue #51)");
				{
					static constexpr const char* kWeatherPresetNames[] = {
						"Custom", "Clear", "Partly Cloudy", "Overcast", "Rain", "Fog"
					};
					int weatherIdx = static_cast<int>(settings.weatherPreset);
					if (ImGui::Combo("Weather Preset", &weatherIdx, kWeatherPresetNames, IM_ARRAYSIZE(kWeatherPresetNames)))
						settings.weatherPreset = static_cast<EWeatherPreset>(weatherIdx);
					if (settings.weatherPreset != EWeatherPreset::Custom)
					{
						ImGui::SliderFloat("Transition Speed", &settings.weatherTransitionSpeed, 0.1f, 3.0f, "%.2f /s");
						ImGui::TextDisabled("Parameters lerp toward preset targets each frame.");
						ImGui::TextDisabled("Switch to Custom for manual control.");
					}
				}

				UiTheme::SectionHeader("Volumetric Clouds");
				UiTheme::ToggleSwitch("Volumetric Clouds", &settings.enableClouds);
				if (settings.enableClouds)
				{
					// When a weather preset is active, manual sliders would fight
					// the preset transition system. Disable them and show a hint.
					const bool presetActive = settings.weatherPreset != EWeatherPreset::Custom;
					if (presetActive)
					{
						ImGui::TextDisabled("Preset active — switch to Custom for manual control.");
						ImGui::BeginDisabled(true);
					}

					ImGui::SliderFloat("Coverage", &settings.cloudCoverage, 0.0f, 0.92f, "%.2f");
					ImGui::SliderFloat("Cloud Density", &settings.cloudDensity, 0.1f, 2.5f, "%.2f");
					ImGui::SliderFloat("Cloud Speed", &settings.cloudSpeed, 0.0f, 4.0f, "%.2f");
					ImGui::SliderFloat("Ground Shadow", &settings.cloudShadowStrength, 0.0f, 1.0f, "%.2f");

					UiTheme::SectionHeader("Cloud Layer (weather-driven)");
					// Clamp so bottom < top always (prevents silent cloud disable
					// when sliders cross each other).
					if (ImGui::SliderFloat("Layer Bottom", &settings.cloudLayerBottomM, 200.0f, 3000.0f, "%.0f m"))
						settings.cloudLayerTopM = std::max(settings.cloudLayerTopM, settings.cloudLayerBottomM + 100.0f);
					if (ImGui::SliderFloat("Layer Top", &settings.cloudLayerTopM, 1000.0f, 6000.0f, "%.0f m"))
						settings.cloudLayerBottomM = std::min(settings.cloudLayerBottomM, settings.cloudLayerTopM - 100.0f);

					UiTheme::SectionHeader("Coverage Map & Noise (issue #51)");
					ImGui::SliderFloat("Coverage Map Scale", &settings.cloudCoverageMapScale, 0.00001f, 0.0005f, "%.6f", ImGuiSliderFlags_Logarithmic);
					ImGui::SliderFloat("Coverage Contrast", &settings.cloudCoverageContrast, 0.0f, 3.0f, "%.2f");
					ImGui::SliderFloat("Noise Scale", &settings.cloudNoiseScale, 0.0001f, 0.001f, "%.6f", ImGuiSliderFlags_Logarithmic);
					ImGui::SliderFloat("Detail Strength", &settings.cloudDetailStrength, 0.0f, 0.6f, "%.2f");

					UiTheme::SectionHeader("Sky-Lit Ambient (issue #51)");
					ImGui::SliderFloat("Ambient Intensity", &settings.cloudAmbientIntensity, 0.0f, 3.0f, "%.2f");
					ImGui::SliderFloat("Ambient Occlusion", &settings.cloudAmbientOcclusion, 0.0f, 2.0f, "%.2f");

					if (presetActive)
						ImGui::EndDisabled();

					// Lighting model (issue #52, phase 3) — not weather-preset driven,
					// stays editable even when a preset is active.
					UiTheme::SectionHeader("Lighting Model (issue #52)");
					ImGui::SliderFloat("Phase G0 (back lobe)", &settings.cloudPhaseG0, -0.95f, 0.95f, "%.2f");
					ImGui::SliderFloat("Phase G1 (forward lobe)", &settings.cloudPhaseG1, -0.95f, 0.95f, "%.2f");
					ImGui::SliderFloat("Phase Blend", &settings.cloudPhaseBlend, 0.0f, 1.0f, "%.2f");
					if (ImGui::SliderFloat("Multi-Scatter A (weight)", &settings.cloudMultiScatterA, 0.0f, 1.0f, "%.2f"))
						settings.cloudMultiScatterB = std::max(settings.cloudMultiScatterB, settings.cloudMultiScatterA);
					if (ImGui::SliderFloat("Multi-Scatter B (extinction)", &settings.cloudMultiScatterB, 0.05f, 1.0f, "%.2f"))
						settings.cloudMultiScatterA = std::min(settings.cloudMultiScatterA, settings.cloudMultiScatterB);
					ImGui::SliderFloat("Multi-Scatter C (phase)", &settings.cloudMultiScatterC, 0.0f, 1.0f, "%.2f");
					ImGui::TextDisabled("A <= B enforced (energy conservation); C widens the scattered lobe.");
					if (ImGui::SliderFloat("Shadow Tap Near", &settings.cloudShadowTapNearM, 20.0f, 1000.0f, "%.0f m"))
						settings.cloudShadowTapFarM = std::max(settings.cloudShadowTapFarM, settings.cloudShadowTapNearM + 10.0f);
					if (ImGui::SliderFloat("Shadow Tap Far", &settings.cloudShadowTapFarM, 50.0f, 3000.0f, "%.0f m"))
						settings.cloudShadowTapNearM = std::min(settings.cloudShadowTapNearM, settings.cloudShadowTapFarM - 10.0f);
				}

				ImGui::EndTabItem();
			}

			// --- Tab 4: Shadows & AO ---
			if (ImGui::BeginTabItem("Shadows"))
			{
				UiTheme::SectionHeader("Ray-Traced Shadows");
				if (settings.rtSupported)
				{
					UiTheme::ToggleSwitch("RT Shadows", &settings.enableRTShadows);
					if (settings.enableRTShadows)
						ImGui::SliderFloat("Sun Radius", &settings.sunAngularRadius, 0.0f, 0.06f, "%.3f");
					ImGui::Checkbox("RT Light Shadows (point/spot)", &settings.enableRTLightShadows);
					if (settings.enableRTLightShadows)
						ImGui::TextDisabled("One shadow ray per tile-list light per pixel.");
				}
				else
				{
					ImGui::TextDisabled("HW Ray Query: unsupported");
				}

				UiTheme::SectionHeader("Bend Studio SSS");
				ImGui::Checkbox("Bend SSS", &settings.enableScreenSpaceShadows);
				if (settings.enableScreenSpaceShadows)
				{
					ImGui::SliderFloat("Thickness", &settings.sssSurfaceThickness, 0.0005f, 0.05f, "%.4f");
					ImGui::SliderFloat("Bilinear Thresh", &settings.sssBilinearThreshold, 0.001f, 0.1f, "%.3f");
					ImGui::SliderFloat("Contrast", &settings.sssShadowContrast, 1.0f, 8.0f, "%.2f");
					ImGui::Checkbox("Ignore Edge Pixels", &settings.sssIgnoreEdgePixels);
					ImGui::Checkbox("Bilinear Offset Mode", &settings.sssBilinearOffsetMode);
					ImGui::Checkbox("Early Out", &settings.sssUseEarlyOut);
					static constexpr const char* kSssDebugNames[] = {"None", "Edge Mask", "Thread Index", "Wave Index"};
					if (ImGui::Combo("SSS Debug", &settings.sssDebugMode, kSssDebugNames, IM_ARRAYSIZE(kSssDebugNames)))
					{
					}
				}

				UiTheme::SectionHeader("Ambient Occlusion");
				static constexpr const char* kAoModeNames[] = {"Off", "GTAO (Screen-Space)", "RTAO (Ray Query)"};
				int							 aoModeIdx = static_cast<int>(settings.aoMode);
				if (ImGui::Combo("AO Mode", &aoModeIdx, kAoModeNames, settings.rtSupported ? 3 : 2))
					settings.aoMode = static_cast<EAOMode>(aoModeIdx);
				if (settings.aoMode != EAOMode::Off)
				{
					ImGui::SliderFloat("AO Radius", &settings.aoRadius, 0.1f, 5.0f, "%.2f m");
					ImGui::SliderFloat("AO Strength", &settings.aoStrength, 0.1f, 3.0f, "%.2f");
				}

				ImGui::EndTabItem();
			}

			// --- Tab 5: Nature ---
			if (ImGui::BeginTabItem("Nature"))
			{
				UiTheme::SectionHeader("Procedural 3D Grass");
				UiTheme::ToggleSwitch("Procedural Grass", &settings.enableProceduralGrass);
				if (settings.enableProceduralGrass)
				{
					ImGui::SliderFloat("Wind Strength", &settings.grassWindStrength, 0.0f, 3.0f, "%.2f");
					ImGui::SliderFloat("Wind Speed##Grass", &settings.grassWindSpeed, 0.0f, 3.0f, "%.2f");
					ImGui::SliderFloat("Fade Distance", &settings.grassFadeDistance, 25.0f, 220.0f, "%.0f m");
				}

				UiTheme::SectionHeader("Water Surface");
				ImGui::SliderFloat("Wave Scale", &settings.waterWaveScale, 0.0f, 2.5f, "%.2f");
				ImGui::SliderFloat("Foam", &settings.waterFoamIntensity, 0.0f, 2.0f, "%.2f");
				ImGui::SliderFloat("Caustics", &settings.waterCausticsIntensity, 0.0f, 3.0f, "%.2f");
				ImGui::SliderFloat("Flow Strength", &settings.waterFlowStrength, 0.0f, 3.0f, "%.2f");
				ImGui::SliderFloat("Detail Normals", &settings.waterDetailNormalStrength, 0.0f, 3.0f, "%.2f");
				ImGui::SliderFloat("SSR", &settings.waterSSRStrength, 0.0f, 2.0f, "%.2f");
				ImGui::SliderFloat("Underwater Fog", &settings.waterUnderwaterFogDensity, 0.0f, 0.5f, "%.3f");
				ImGui::SliderFloat("Specular AA", &settings.waterSpecularAAStrength, 0.0f, 3.0f, "%.2f");
				static constexpr const char* kWaterPresetNames[] = {
					"Clear lake", "Jerlov I", "Jerlov IA", "Jerlov IB",
					"Jerlov II", "Jerlov III", "Humic lake"
				};
				const int waterPresetIndex = std::clamp(
					static_cast<int>(std::lround(settings.waterMurkiness * 6.0f)), 0, 6);
				if (ImGui::BeginCombo("Water optical preset", kWaterPresetNames[waterPresetIndex]))
				{
					for (int i = 0; i < IM_ARRAYSIZE(kWaterPresetNames); ++i)
					{
						const bool selected = i == waterPresetIndex;
						if (ImGui::Selectable(kWaterPresetNames[i], selected))
							settings.waterMurkiness = static_cast<float>(i) / 6.0f;
						if (selected)
							ImGui::SetItemDefaultFocus();
					}
					ImGui::EndCombo();
				}
				ImGui::SliderFloat("Optical preset blend", &settings.waterMurkiness, 0.0f, 1.0f, "%.3f");
				ImGui::SliderFloat("Wind Speed##Water", &settings.waterWindSpeed, 0.0f, 15.0f, "%.1f m/s");
				ImGui::Checkbox("Planar Reflection", &settings.enableWaterPlanarReflection);
				if (settings.enableWaterPlanarReflection)
					ImGui::SliderFloat("Planar Reflection Strength", &settings.waterPlanarReflectionStrength, 0.0f, 1.0f, "%.2f");
				ImGui::Checkbox("Refraction Target", &settings.enableWaterRefractionTarget);
				if (settings.enableWaterRefractionTarget)
					ImGui::SliderFloat("Refraction Target Strength", &settings.waterRefractionTargetStrength, 0.0f, 1.0f, "%.2f");
				ImGui::SliderFloat("Foam Persistence", &settings.waterFoamPersistence, 0.0f, 1.0f, "%.2f");
				ImGui::SliderFloat("Foam Lifetime", &settings.waterFoamLifetime, 0.1f, 10.0f, "%.1f s");

				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}
	}
}

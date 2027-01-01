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
#include <Editor/Editor.hpp>
#include <Editor/UiTheme.hpp>
#include <Editor/WorldSettingsPanel.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <algorithm>
#include <cmath>
#include <imgui.h>

namespace BetterThanNothing
{
	WorldSettingsPanel::WorldSettingsPanel() : Panel("World Settings") {}

	void WorldSettingsPanel::OnRender(Scene* scene)
	{
		auto& settings = RenderSettings::Get();

		UiTheme::DrawWindowTopAccent();

		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;

		// --- Section selector ---
		static constexpr const char* kSectionNames[] = {
			"Sun",
			"Atmosphere & IBL",
			"Weather Presets",
			"Volumetric Clouds",
			"Procedural Grass",
		};
		int sectionIdx = static_cast<int>(m_activeSection);
		if (UiTheme::LabelCombo("Section", &sectionIdx, kSectionNames, IM_ARRAYSIZE(kSectionNames)))
			m_activeSection = static_cast<EWorldSettingsSection>(sectionIdx);

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		// --- Render only the active section ---
		switch (m_activeSection)
		{
			case EWorldSettingsSection::Sun:
			{
				UiTheme::SectionHeader("SUN");
				Vector3 currentDir{};
				bool	hasDirLight = false;
				if (snapshot && snapshot->primaryDirectionalLightDirection.has_value())
				{
					currentDir = *snapshot->primaryDirectionalLightDirection;
					hasDirLight = true;
				}
				else if (scene)
				{
					if (auto dirView = scene->GetView<DirectionalLightComponent>(); dirView.begin() != dirView.end())
					{
						currentDir = dirView.get<DirectionalLightComponent>(*dirView.begin()).direction;
						hasDirLight = true;
					}
				}

				if (hasDirLight)
				{
					const Vector3	sunDir = (currentDir * -1.0f).Normalized();
					constexpr float kRadToDeg = 180.0f / 3.14159265359f;
					constexpr float kDegToRad = 3.14159265359f / 180.0f;

					float elevationDeg = std::asin(std::clamp(sunDir.GetY(), -1.0f, 1.0f)) * kRadToDeg;
					float azimuthDeg = std::atan2(sunDir.GetZ(), sunDir.GetX()) * kRadToDeg;
					if (azimuthDeg < 0.0f)
						azimuthDeg += 360.0f;

					bool sunChanged = false;
					sunChanged |= UiTheme::LabelSliderFloat("Elevation", &elevationDeg, -5.0f, 89.0f, "%.1f deg");
					sunChanged |= UiTheme::LabelSliderFloat("Azimuth", &azimuthDeg, 0.0f, 360.0f, "%.1f deg");
					if (sunChanged)
					{
						const float	  elevRad = elevationDeg * kDegToRad;
						const float	  azimRad = azimuthDeg * kDegToRad;
						const Vector3 newSunDir(std::cos(elevRad) * std::cos(azimRad), std::sin(elevRad), std::cos(elevRad) * std::sin(azimRad));
						const Vector3 newDir = (newSunDir * -1.0f).Normalized();
						if (m_ownerEditor && snapshot)
						{
							m_ownerEditor->EnqueueSceneCommand([newDir](Scene& s) {
								if (auto dirView = s.GetView<DirectionalLightComponent>(); dirView.begin() != dirView.end())
								{
									auto& light = dirView.get<DirectionalLightComponent>(*dirView.begin());
									light.direction = newDir;
									light.ResetInterpolationHistory();
								}
							});
						}
						else if (scene)
						{
							if (auto dirView = scene->GetView<DirectionalLightComponent>(); dirView.begin() != dirView.end())
							{
								auto& light = dirView.get<DirectionalLightComponent>(*dirView.begin());
								light.direction = newDir;
								light.ResetInterpolationHistory();
							}
						}
					}
				}
				break;
			}

			case EWorldSettingsSection::Atmosphere:
			{
				UiTheme::SectionHeader("ATMOSPHERE & IBL");
				const bool atmoPresetActive = settings.weatherPreset != EWeatherPreset::Custom;
				if (atmoPresetActive)
					ImGui::BeginDisabled(true);
				UiTheme::LabelSliderFloat("Sky Luminance", &settings.skyLuminanceNits, 1000.0f, 15000.0f, "%.0f nits");
				UiTheme::LabelSliderFloat("Irradiance Scale", &settings.irradianceIntensity, 0.0f, 3.0f, "%.2f");
				if (atmoPresetActive)
					ImGui::EndDisabled();
				UiTheme::LabelSliderFloat("Altitude", &settings.atmosphereAltitudeKm, 0.01f, 80.0f, "%.2f km", 180.0f, ImGuiSliderFlags_Logarithmic);
				if (atmoPresetActive)
					ImGui::BeginDisabled(true);
				UiTheme::LabelSliderFloat("Mie Anisotropy", &settings.atmosphereMieAnisotropy, 0.0f, 0.95f, "%.2f");
				UiTheme::LabelSliderFloat("Multi-Scatter", &settings.atmosphereMultiScatteringFactor, 0.0f, 2.0f, "%.2f");
				UiTheme::LabelSliderFloat("Atmo Density", &settings.atmosphereDensityScale, 0.1f, 3.0f, "%.2f");
				if (atmoPresetActive)
					ImGui::EndDisabled();
				break;
			}

			case EWorldSettingsSection::WeatherPresets:
			{
				UiTheme::SectionHeader("WEATHER PRESETS");
				static constexpr const char* kWeatherPresetNames[] = {"Custom", "Clear", "Partly Cloudy", "Overcast", "Rain", "Fog"};
				int							 weatherIdx = static_cast<int>(settings.weatherPreset);
				if (UiTheme::LabelCombo("Preset", &weatherIdx, kWeatherPresetNames, IM_ARRAYSIZE(kWeatherPresetNames)))
					settings.weatherPreset = static_cast<EWeatherPreset>(weatherIdx);
				if (settings.weatherPreset != EWeatherPreset::Custom)
				{
					UiTheme::LabelSliderFloat("Transition Speed", &settings.weatherTransitionSpeed, 0.1f, 3.0f, "%.2f /s");
					ImGui::TextDisabled("Parameters lerp toward preset targets.");
					ImGui::TextDisabled("Switch to Custom for manual control.");
				}
				break;
			}

			case EWorldSettingsSection::VolumetricClouds:
			{
				UiTheme::SectionHeader("VOLUMETRIC CLOUDS");
				UiTheme::LabelToggle("Clouds", &settings.enableClouds);
				if (settings.enableClouds)
				{
					const bool presetActive = settings.weatherPreset != EWeatherPreset::Custom;
					if (presetActive)
					{
						ImGui::TextDisabled("Preset active — switch to Custom for manual control.");
						ImGui::BeginDisabled(true);
					}

					UiTheme::LabelSliderFloat("Coverage", &settings.cloudCoverage, 0.0f, 0.92f, "%.2f");
					UiTheme::LabelSliderFloat("Density", &settings.cloudDensity, 0.1f, 2.5f, "%.2f");
					ImGui::TextDisabled("Wind: select WindSystem in Scene Panel.");
					UiTheme::LabelSliderFloat("Ground Shadow", &settings.cloudShadowStrength, 0.0f, 1.0f, "%.2f");

					UiTheme::SectionHeader("CLOUD LAYER");
					if (UiTheme::LabelSliderFloat("Layer Bottom", &settings.cloudLayerBottomM, 200.0f, 3000.0f, "%.0f m"))
						settings.cloudLayerTopM = std::max(settings.cloudLayerTopM, settings.cloudLayerBottomM + 100.0f);
					if (UiTheme::LabelSliderFloat("Layer Top", &settings.cloudLayerTopM, 1000.0f, 6000.0f, "%.0f m"))
						settings.cloudLayerBottomM = std::min(settings.cloudLayerBottomM, settings.cloudLayerTopM - 100.0f);

					UiTheme::SectionHeader("COVERAGE MAP & NOISE");
					UiTheme::LabelSliderFloat("Coverage Map Scale", &settings.cloudCoverageMapScale, 0.00001f, 0.0005f, "%.6f", 180.0f, ImGuiSliderFlags_Logarithmic);
					UiTheme::LabelSliderFloat("Coverage Contrast", &settings.cloudCoverageContrast, 0.0f, 3.0f, "%.2f");
					UiTheme::LabelSliderFloat("Noise Scale", &settings.cloudNoiseScale, 0.0001f, 0.001f, "%.6f", 180.0f, ImGuiSliderFlags_Logarithmic);
					UiTheme::LabelSliderFloat("Detail Strength", &settings.cloudDetailStrength, 0.0f, 0.6f, "%.2f");

					UiTheme::SectionHeader("SKY-LIT AMBIENT");
					UiTheme::LabelSliderFloat("Ambient Intensity", &settings.cloudAmbientIntensity, 0.0f, 3.0f, "%.2f");
					UiTheme::LabelSliderFloat("Ambient Occlusion", &settings.cloudAmbientOcclusion, 0.0f, 2.0f, "%.2f");

					if (presetActive)
						ImGui::EndDisabled();

					UiTheme::SectionHeader("LIGHTING MODEL");
					UiTheme::LabelSliderFloat("Phase G0 (back lobe)", &settings.cloudPhaseG0, -0.95f, 0.95f, "%.2f");
					UiTheme::LabelSliderFloat("Phase G1 (forward lobe)", &settings.cloudPhaseG1, -0.95f, 0.95f, "%.2f");
					UiTheme::LabelSliderFloat("Phase Blend", &settings.cloudPhaseBlend, 0.0f, 1.0f, "%.2f");
					if (UiTheme::LabelSliderFloat("Multi-Scatter A (weight)", &settings.cloudMultiScatterA, 0.0f, 1.0f, "%.2f"))
						settings.cloudMultiScatterB = std::max(settings.cloudMultiScatterB, settings.cloudMultiScatterA);
					if (UiTheme::LabelSliderFloat("Multi-Scatter B (extinction)", &settings.cloudMultiScatterB, 0.05f, 1.0f, "%.2f"))
						settings.cloudMultiScatterA = std::min(settings.cloudMultiScatterA, settings.cloudMultiScatterB);
					UiTheme::LabelSliderFloat("Multi-Scatter C (phase)", &settings.cloudMultiScatterC, 0.0f, 1.0f, "%.2f");
					if (UiTheme::LabelSliderFloat("Shadow Tap Near", &settings.cloudShadowTapNearM, 20.0f, 1000.0f, "%.0f m"))
						settings.cloudShadowTapFarM = std::max(settings.cloudShadowTapFarM, settings.cloudShadowTapNearM + 10.0f);
					if (UiTheme::LabelSliderFloat("Shadow Tap Far", &settings.cloudShadowTapFarM, 50.0f, 3000.0f, "%.0f m"))
						settings.cloudShadowTapNearM = std::min(settings.cloudShadowTapNearM, settings.cloudShadowTapFarM - 10.0f);

					UiTheme::SectionHeader("QUALITY & NUBIS CONTROLS");
					static constexpr const char* kCloudQualityNames[] = {"Low", "Medium", "High"};
					int							 qualityIdx = static_cast<int>(settings.cloudQualityPreset);
					if (UiTheme::LabelCombo("Quality Preset", &qualityIdx, kCloudQualityNames, IM_ARRAYSIZE(kCloudQualityNames)))
						RenderSettings::ApplyCloudQualityPreset(settings, static_cast<ECloudQualityPreset>(qualityIdx));

					UiTheme::LabelToggle("Froxel Aerial Perspective", &settings.enableFroxelAP);
					UiTheme::LabelToggle("Raymarched Cloud Shadow Map", &settings.enableCloudShadowMap);
					UiTheme::LabelToggle("Cirrus Layer (8 km)", &settings.enableCloudCirrus);
					UiTheme::LabelToggle("Sun Light Shafts", &settings.enableCloudLightShafts);

					UiTheme::LabelSliderFloat("Silver Intensity", &settings.cloudSilverIntensity, 0.0f, 2.0f, "%.2f");
					UiTheme::LabelSliderFloat("Silver Spread", &settings.cloudSilverSpread, 0.05f, 0.95f, "%.2f");
					UiTheme::LabelSliderFloat("Wind Skew", &settings.cloudWindSkew, 0.0f, 1.5f, "%.2f");
					UiTheme::LabelSliderFloat("Anvil Bias", &settings.cloudAnvilBias, 0.0f, 1.0f, "%.2f");
					UiTheme::LabelSliderFloat("Temporal Blend", &settings.cloudTemporalBlend, 0.0f, 0.96f, "%.2f");
					if (settings.enableCloudCirrus)
						UiTheme::LabelSliderFloat("Cirrus Coverage", &settings.cloudCirrusCoverage, 0.0f, 0.8f, "%.2f");
					if (settings.enableCloudLightShafts)
						UiTheme::LabelSliderFloat("Light Shaft Intensity", &settings.cloudLightShaftIntensity, 0.0f, 2.0f, "%.2f");
				}
				break;
			}

			case EWorldSettingsSection::ProceduralGrass:
			{
				UiTheme::SectionHeader("PROCEDURAL GRASS");
				UiTheme::LabelToggle("Grass", &settings.enableProceduralGrass);
				if (settings.enableProceduralGrass)
				{
					UiTheme::LabelToggle("GPU Instanced Grass", &settings.enableGpuGrass);
					ImGui::TextDisabled("Wind: select WindSystem in Scene Panel.");
					UiTheme::LabelSliderFloat("Fade Distance", &settings.grassFadeDistance, 25.0f, 220.0f, "%.0f m");
					UiTheme::LabelSliderFloat("Density Scale", &settings.grassDensityScale, 0.0f, 2.0f, "%.2f");
					UiTheme::LabelSliderFloat("Translucency", &settings.grassTranslucency, 0.0f, 2.0f, "%.2f");
					UiTheme::LabelSliderFloat("Shadow Mask", &settings.grassShadowMaskStrength, 0.0f, 1.0f, "%.2f");
					UiTheme::LabelSliderFloat("Far Parallax", &settings.grassFarParallaxStrength, 0.0f, 1.5f, "%.2f");
					if (settings.enableGpuGrass)
					{
						UiTheme::LabelToggle("Physics Simulation", &settings.enableGrassSimulation);
						UiTheme::LabelToggle("Object Collisions", &settings.enableGrassCollisions);
						if (settings.enableGrassCollisions)
						{
							UiTheme::LabelToggle("Camera Collider", &settings.enableGrassCameraCollider);
							if (settings.enableGrassCameraCollider)
								UiTheme::LabelSliderFloat("Collider Radius", &settings.grassCameraColliderRadius, 0.25f, 4.0f, "%.2f m");
							UiTheme::LabelSliderFloat("Collision Decay", &settings.grassCollisionDecayRate, 0.05f, 2.0f, "%.2f");
						}
						UiTheme::LabelToggle("Orientation Cull", &settings.enableGrassOrientationCull);
						if (settings.enableGrassOrientationCull)
							UiTheme::LabelSliderFloat("Orient Threshold", &settings.grassOrientationCullThreshold, 0.50f, 0.99f, "%.2f");
						UiTheme::LabelToggle("Distance Cull", &settings.enableGrassDistanceCull);
						UiTheme::LabelToggle("Occlusion Cull", &settings.enableGrassOcclusionCull);
					}
					else
					{
						UiTheme::LabelToggle("Cast RT Shadows", &settings.grassCastRTShadows);
						if (settings.grassCastRTShadows)
							UiTheme::LabelSliderFloat("RT Shadow Radius", &settings.grassRTShadowRadius, 5.0f, 120.0f, "%.0f m");
					}
				}
				break;
			}

			case EWorldSettingsSection::Count:
				break;
		}
	}
}

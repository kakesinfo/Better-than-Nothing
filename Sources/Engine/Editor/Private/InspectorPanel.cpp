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
#include <Editor/InspectorPanel.hpp>
#include <Editor/UiTheme.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/WindSystem.hpp>
#include <algorithm>
#include <cmath>
#include <imgui.h>

namespace BetterThanNothing
{
	InspectorPanel::InspectorPanel() : Panel("Inspector") {}

	void InspectorPanel::OnRender(Scene* scene)
	{
		DrawInspector(scene);
	}

	// --- Shared widget helpers (issue #121) ---
	// These draw the ImGui widgets for each component type and modify the
	// passed-by-reference values. The caller (snapshot path or direct path)
	// decides how to apply the changes (EnqueueSceneCommand vs direct write).
	// Returns true if any value was modified.

	bool InspectorPanel::DrawTransformWidgets(Vector3& position, Quaternion& rotation, Vector3& scale)
	{
		bool changed = false;

		float pos[3] = {position.GetX(), position.GetY(), position.GetZ()};
		if (ImGui::DragFloat3("Position", pos, 0.05f))
		{
			position = Vector3(pos[0], pos[1], pos[2]);
			changed = true;
		}

		Vector3 eulerDeg = rotation.ToEulerDegrees();
		float	rot[3] = {eulerDeg.GetX(), eulerDeg.GetY(), eulerDeg.GetZ()};
		if (ImGui::DragFloat3("Rotation", rot, 0.5f))
		{
			rotation = Quaternion::FromEulerDegrees(Vector3(rot[0], rot[1], rot[2])).Normalized();
			changed = true;
		}

		float scl[3] = {scale.GetX(), scale.GetY(), scale.GetZ()};
		if (ImGui::DragFloat3("Scale", scl, 0.01f))
		{
			scale = Vector3(scl[0], scl[1], scl[2]);
			changed = true;
		}

		return changed;
	}

	bool InspectorPanel::DrawCameraWidgets(float& aperture, float& shutterSpeed, float& iso, float& evComp, const float ev100, const float exposure)
	{
		UiTheme::SectionHeader("Camera");

		float shutterDenom = 1.0f / shutterSpeed;
		bool  changed = false;
		changed |= UiTheme::LabelSliderFloat("Aperture", &aperture, 1.4f, 22.0f, "f/%.1f");
		changed |= UiTheme::LabelSliderFloat("Shutter", &shutterDenom, 1.0f, 4000.0f, "1/%.0f s", 180.0f, ImGuiSliderFlags_Logarithmic);
		changed |= UiTheme::LabelSliderFloat("ISO", &iso, 50.0f, 6400.0f, "%.0f", 180.0f, ImGuiSliderFlags_Logarithmic);
		changed |= UiTheme::LabelSliderFloat("EV Comp", &evComp, -5.0f, 5.0f, "%+.2f EV");
		if (changed)
			shutterSpeed = 1.0f / shutterDenom;

		ImGui::TextDisabled("EV100: %.2f  (Pre-Exp: %.2e)", ev100, exposure);

		UiTheme::SectionHeader("Presets");
		if (ImGui::SmallButton("Sunny 16"))
		{
			aperture = 16.0f;
			shutterSpeed = 1.0f / 125.0f;
			iso = 100.0f;
			evComp = 0.0f;
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Courtyard"))
		{
			aperture = 11.0f;
			shutterSpeed = 1.0f / 125.0f;
			iso = 100.0f;
			evComp = 0.0f;
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Indoor"))
		{
			aperture = 2.8f;
			shutterSpeed = 1.0f / 60.0f;
			iso = 400.0f;
			evComp = 0.0f;
			changed = true;
		}

		return changed;
	}

	bool InspectorPanel::DrawDirectionalLightWidgets(Vector3& direction, Vector3& color, float& illuminanceLux)
	{
		UiTheme::SectionHeader("Directional Light");
		bool changed = false;

		float dir[3] = {direction.GetX(), direction.GetY(), direction.GetZ()};
		if (ImGui::DragFloat3("Direction", dir, 0.02f))
		{
			direction = Vector3(dir[0], dir[1], dir[2]).Normalized();
			changed = true;
		}

		float col[3] = {color.GetX(), color.GetY(), color.GetZ()};
		if (ImGui::ColorEdit3("Color", col))
		{
			color = Vector3(col[0], col[1], col[2]);
			changed = true;
		}

		if (ImGui::DragFloat("Illuminance", &illuminanceLux, 500.0f, 0.0f, 150000.0f, "%.0f lx"))
			changed = true;

		if (ImGui::SmallButton("Sun 100k"))
		{
			illuminanceLux = 100000.0f;
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Overcast 15k"))
		{
			illuminanceLux = 15000.0f;
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Sunset 3k"))
		{
			illuminanceLux = 3000.0f;
			changed = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Moon 0.25"))
		{
			illuminanceLux = 0.25f;
			changed = true;
		}

		return changed;
	}

	bool InspectorPanel::DrawPointLightWidgets(Vector3& color, float& powerLm, float& radius)
	{
		UiTheme::SectionHeader("Point Light");
		bool changed = false;

		float col[3] = {color.GetX(), color.GetY(), color.GetZ()};
		if (ImGui::ColorEdit3("Color", col))
		{
			color = Vector3(col[0], col[1], col[2]);
			changed = true;
		}

		if (ImGui::DragFloat("Power", &powerLm, 100.0f, 0.0f, 500000.0f, "%.0f lm"))
			changed = true;

		if (ImGui::DragFloat("Radius", &radius, 0.5f, 0.5f, 200.0f, "%.1f m"))
			changed = true;

		const float candela = powerLm / (4.0f * 3.14159265359f);
		ImGui::TextDisabled("Intensity: %.1f cd", candela);

		return changed;
	}

	void InspectorPanel::DrawMeshInfo(const uint64_t meshId, const uint64_t materialId, const uint64_t textureId)
	{
		UiTheme::SectionHeader("Mesh");
		ImGui::Text("Mesh ID: %llu", static_cast<unsigned long long>(meshId));
		ImGui::Text("Material ID: %llu", static_cast<unsigned long long>(materialId));
		ImGui::Text("Texture ID: %llu", static_cast<unsigned long long>(textureId));
	}

	void InspectorPanel::DrawWindInspector(WindComponent& wind, const entt::entity entity, const bool enqueueCommands)
	{
		UiTheme::SectionHeader("WIND SYSTEM");
		bool windChanged = false;

		static constexpr const char* kBeaufortLabels[] = {
			"0 - Calm",			"1 - Light air",	  "2 - Light breeze", "3 - Gentle breeze", "4 - Moderate breeze",
			"5 - Fresh breeze", "6 - Strong breeze",  "7 - High wind",	  "8 - Gale",		   "9 - Strong gale",
			"10 - Storm",		"11 - Violent storm", "12 - Hurricane",
		};
		int beaufort = SpeedToBeaufort(wind.baseSpeed);
		if (UiTheme::LabelCombo("Beaufort Scale", &beaufort, kBeaufortLabels, IM_ARRAYSIZE(kBeaufortLabels)))
		{
			wind.baseSpeed = BeaufortToSpeed(beaufort);
			windChanged = true;
		}
		ImGui::TextDisabled("Effect: %s", GetBeaufortEffect(beaufort));

		windChanged |= UiTheme::LabelSliderFloat("Base Speed", &wind.baseSpeed, 0.0f, 35.0f, "%.1f m/s");
		windChanged |= UiTheme::LabelSliderFloat("Azimuth", &wind.azimuthDegrees, 0.0f, 360.0f, "%.1f deg");
		windChanged |= UiTheme::LabelSliderFloat("Elevation", &wind.elevationDegrees, -45.0f, 45.0f, "%.1f deg");
		windChanged |= UiTheme::LabelSliderFloat("Gust Strength", &wind.gustStrength, 0.0f, 2.0f, "%.2f");
		windChanged |= UiTheme::LabelSliderFloat("Gust Frequency", &wind.gustFrequency, 0.0f, 2.0f, "%.2f Hz");
		windChanged |= UiTheme::LabelSliderFloat("Turb Amplitude", &wind.turbulenceAmplitude, 0.0f, 2.0f, "%.2f");
		windChanged |= UiTheme::LabelSliderFloat("Turb Scale", &wind.turbulenceScale, 0.01f, 0.50f, "%.3f");
		windChanged |= UiTheme::LabelSliderFloat("Turb Time Scale", &wind.turbulenceTimeScale, 0.0f, 2.0f, "%.2f");
		windChanged |= UiTheme::LabelSliderFloat("Drift Amplitude", &wind.directionDriftAmplitudeDeg, 0.0f, 45.0f, "%.1f deg");
		windChanged |= UiTheme::LabelToggle("Pause Wind", &wind.paused);

		ImGui::TextDisabled("t=%.1fs | eff=%.1f m/s", wind.windTime, wind.effectiveSpeed);

		if (ImGui::TreeNode("Altitude Wind (Clouds)"))
		{
			windChanged |= UiTheme::LabelToggle("Independent", &wind.altitudeIndependent);
			if (wind.altitudeIndependent)
			{
				windChanged |= UiTheme::LabelSliderFloat("Alt Azimuth", &wind.altitudeAzimuthDegrees, 0.0f, 360.0f, "%.1f deg");
				windChanged |= UiTheme::LabelSliderFloat("Alt Speed", &wind.altitudeSpeed, 0.0f, 120.0f, "%.1f m/s");
			}
			else
			{
				windChanged |= UiTheme::LabelSliderFloat("Alt Azimuth Offset", &wind.altitudeAzimuthOffsetDeg, -180.0f, 180.0f, "%+.1f deg");
				windChanged |= UiTheme::LabelSliderFloat("Alt Speed Ratio", &wind.altitudeSpeedScale, 0.0f, 15.0f, "%.2fx");
			}
			ImGui::TreePop();
		}

		if (ImGui::TreeNode("System Multipliers"))
		{
			windChanged |= UiTheme::LabelSliderFloat("Grass Mult", &wind.grassMultiplier, 0.0f, 3.0f, "%.2fx");
			windChanged |= UiTheme::LabelSliderFloat("Cloud Mult", &wind.cloudMultiplier, 0.0f, 3.0f, "%.2fx");
			windChanged |= UiTheme::LabelSliderFloat("Water Mult", &wind.waterMultiplier, 0.0f, 3.0f, "%.2fx");
			ImGui::TreePop();
		}

		if (ImGui::TreeNode("Debug & Authoring"))
		{
			windChanged |= UiTheme::LabelToggle("Global Override", &wind.overrideEnabled);
			if (wind.overrideEnabled)
			{
				float vec[3] = {wind.overrideVector.GetX(), wind.overrideVector.GetY(), wind.overrideVector.GetZ()};
				if (ImGui::DragFloat3("Override Vec (m/s)", vec, 0.1f, -40.0f, 40.0f, "%.1f"))
				{
					wind.overrideVector = Vector3(vec[0], vec[1], vec[2]);
					windChanged = true;
				}
			}
			auto& settings = RenderSettings::Get();
			UiTheme::LabelToggle("Show 3D Vectors", &settings.debugShowWindVectors);
			if (settings.debugShowWindVectors)
			{
				static constexpr const char* kVecColorModes[] = {"Magnitude", "Direction RGB"};
				UiTheme::LabelCombo("Vector Color", &settings.debugWindVectorColorMode, kVecColorModes, IM_ARRAYSIZE(kVecColorModes));
				UiTheme::LabelSliderFloat("Grid Extent", &settings.debugWindGridExtentM, 8.0f, 64.0f, "%.0f m");
			}
			ImGui::TreePop();
		}

		if (windChanged && enqueueCommands && m_ownerEditor)
		{
			m_ownerEditor->EnqueueSceneCommand([updated = wind, entity](Scene& s) {
				if (!s.GetRegistry().valid(entity))
					return;
				if (auto* w = s.GetRegistry().try_get<WindComponent>(entity))
				{
					w->azimuthDegrees = updated.azimuthDegrees;
					w->elevationDegrees = updated.elevationDegrees;
					w->baseSpeed = updated.baseSpeed;
					w->gustStrength = updated.gustStrength;
					w->gustFrequency = updated.gustFrequency;
					w->turbulenceAmplitude = updated.turbulenceAmplitude;
					w->turbulenceScale = updated.turbulenceScale;
					w->turbulenceTimeScale = updated.turbulenceTimeScale;
					w->directionDriftAmplitudeDeg = updated.directionDriftAmplitudeDeg;
					w->directionDriftFrequency = updated.directionDriftFrequency;
					w->paused = updated.paused;
					w->grassMultiplier = updated.grassMultiplier;
					w->cloudMultiplier = updated.cloudMultiplier;
					w->waterMultiplier = updated.waterMultiplier;
					w->altitudeIndependent = updated.altitudeIndependent;
					w->altitudeAzimuthOffsetDeg = updated.altitudeAzimuthOffsetDeg;
					w->altitudeSpeedScale = updated.altitudeSpeedScale;
					w->altitudeAzimuthDegrees = updated.altitudeAzimuthDegrees;
					w->altitudeSpeed = updated.altitudeSpeed;
					w->overrideEnabled = updated.overrideEnabled;
					w->overrideVector = updated.overrideVector;
				}
			});
		}
	}

	void InspectorPanel::DrawWaterInspector()
	{
		UiTheme::SectionHeader("WATER SURFACE");
		auto& settings = RenderSettings::Get();

		UiTheme::LabelSliderFloat("Wave Scale", &settings.waterWaveScale, 0.0f, 2.5f, "%.2f");
		UiTheme::LabelSliderFloat("Foam", &settings.waterFoamIntensity, 0.0f, 2.0f, "%.2f");
		UiTheme::LabelSliderFloat("Caustics", &settings.waterCausticsIntensity, 0.0f, 3.0f, "%.2f");
		UiTheme::LabelSliderFloat("Flow Strength", &settings.waterFlowStrength, 0.0f, 3.0f, "%.2f");
		UiTheme::LabelSliderFloat("Detail Normals", &settings.waterDetailNormalStrength, 0.0f, 3.0f, "%.2f");
		UiTheme::LabelSliderFloat("SSR", &settings.waterSSRStrength, 0.0f, 2.0f, "%.2f");
		UiTheme::LabelSliderFloat("Underwater Fog", &settings.waterUnderwaterFogDensity, 0.0f, 0.5f, "%.3f");
		UiTheme::LabelSliderFloat("Specular AA", &settings.waterSpecularAAStrength, 0.0f, 3.0f, "%.2f");

		static constexpr const char* kWaterPresetNames[] = {"Clear lake", "Jerlov I",	"Jerlov IA", "Jerlov IB",
															"Jerlov II",  "Jerlov III", "Humic lake"};
		int							 waterPresetIdx = std::clamp(static_cast<int>(std::lround(settings.waterMurkiness * 6.0f)), 0, 6);
		if (UiTheme::LabelCombo("Optical Preset", &waterPresetIdx, kWaterPresetNames, IM_ARRAYSIZE(kWaterPresetNames)))
			settings.waterMurkiness = static_cast<float>(waterPresetIdx) / 6.0f;
		UiTheme::LabelSliderFloat("Preset Blend", &settings.waterMurkiness, 0.0f, 1.0f, "%.3f");

		UiTheme::LabelToggle("Planar Reflection", &settings.enableWaterPlanarReflection);
		if (settings.enableWaterPlanarReflection)
			UiTheme::LabelSliderFloat("Reflection Strength", &settings.waterPlanarReflectionStrength, 0.0f, 1.0f, "%.2f");
		UiTheme::LabelToggle("Refraction Target", &settings.enableWaterRefractionTarget);
		if (settings.enableWaterRefractionTarget)
			UiTheme::LabelSliderFloat("Refraction Strength", &settings.waterRefractionTargetStrength, 0.0f, 1.0f, "%.2f");
		UiTheme::LabelSliderFloat("Foam Persistence", &settings.waterFoamPersistence, 0.0f, 1.0f, "%.2f");
		UiTheme::LabelSliderFloat("Foam Lifetime", &settings.waterFoamLifetime, 0.1f, 10.0f, "%.1f s");
	}

	void InspectorPanel::DrawInspector(Scene* scene)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;
		const entt::entity		   selectedEntity = m_ownerEditor ? m_ownerEditor->GetSelectedEntity() : entt::null;

		UiTheme::SectionHeader("Inspector");

		if (selectedEntity == entt::null)
		{
			ImGui::TextDisabled("No entity selected.");
			ImGui::TextDisabled("Click an entity in the Scene panel.");
			return;
		}

		if (snapshot && m_ownerEditor)
		{
			const EditorEntitySnapshot* node = snapshot->Find(selectedEntity);
			if (!node)
			{
				m_ownerEditor->SetSelectedEntity(entt::null);
				ImGui::TextDisabled("No entity selected.");
				return;
			}

			const entt::entity entity = selectedEntity;

			if (!node->name.empty())
				ImGui::Text("Name: %s", node->name.c_str());

			// Hide Transform for pure data/system entities (WindSystem, WaterSystem)
			const bool isSystemEntity = node->hasWind || node->hasWaterSystem;
			if (node->hasTransform && !isSystemEntity)
			{
				Vector3	   pos = node->position;
				Quaternion rot = node->rotation;
				Vector3	   scale = node->scale;
				if (DrawTransformWidgets(pos, rot, scale))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, pos, rot, scale](Scene& s) {
						if (s.GetRegistry().valid(entity))
						{
							if (auto* t = s.GetRegistry().try_get<TransformComponent>(entity))
							{
								t->SetPosition(pos);
								t->SetRotation(rot);
								t->SetScale(scale);
								t->ResetInterpolationHistory();
							}
							if (auto* cam = s.GetRegistry().try_get<CameraComponent>(entity))
								cam->ResetInterpolationHistory();
						}
					});
				}
			}

			if (node->hasCamera)
			{
				float aperture = node->aperture;
				float shutterSpeed = node->shutterSpeed;
				float iso = node->iso;
				float evComp = node->evCompensation;
				if (DrawCameraWidgets(aperture, shutterSpeed, iso, evComp, node->ev100, node->exposure))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, aperture, shutterSpeed, iso, evComp](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* cam = s.GetRegistry().try_get<CameraComponent>(entity))
								cam->SetPhysicalExposure(aperture, shutterSpeed, iso, evComp);
					});
				}
			}

			if (node->hasDirectionalLight)
			{
				Vector3 direction = node->dirLightDirection;
				Vector3 color = node->dirLightColor;
				float	lux = node->dirLightIlluminanceLux;
				if (DrawDirectionalLightWidgets(direction, color, lux))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, direction, color, lux](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<DirectionalLightComponent>(entity))
							{
								l->direction = direction;
								l->color = color;
								l->illuminanceLux = lux;
								l->ResetInterpolationHistory();
							}
					});
				}
			}

			if (node->hasPointLight)
			{
				Vector3 color = node->pointLightColor;
				float	power = node->pointLightPowerLm;
				float	radius = node->pointLightRadius;
				if (DrawPointLightWidgets(color, power, radius))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, color, power, radius](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<PointLightComponent>(entity))
							{
								l->color = color;
								l->luminousPowerLm = power;
								l->radius = radius;
							}
					});
				}
			}

			if (node->hasMesh)
			{
				DrawMeshInfo(node->meshId, node->materialId, node->textureId);
			}

			// --- Wind System inspector (issue #121) ---
			if (entity == snapshot->windEntity && snapshot->wind.has_value())
			{
				WindComponent windCopy = *snapshot->wind;
				DrawWindInspector(windCopy, entity, true);
			}

			// --- Water System inspector (issue #121) ---
			if (node->hasWaterSystem)
			{
				DrawWaterInspector();
			}
			return;
		}

		if (!scene || !scene->GetRegistry().valid(selectedEntity))
		{
			if (m_ownerEditor)
				m_ownerEditor->SetSelectedEntity(entt::null);
			return;
		}

		const SceneObject obj = scene->GetObject(selectedEntity);

		if (const auto* nameComp = obj.TryGetComponent<NameComponent>())
			ImGui::Text("Name: %s", nameComp->name.c_str());

		// Hide Transform for pure data/system entities (WindSystem, WaterSystem)
		const bool isSystemEntity = obj.TryGetComponent<WindComponent>() != nullptr || obj.TryGetComponent<WaterSystemComponent>() != nullptr;
		if (auto* transform = obj.TryGetComponent<TransformComponent>(); transform && !isSystemEntity)
		{
			Vector3	   pos = transform->position;
			Quaternion rot = transform->rotation;
			Vector3	   scale = transform->scale;
			if (DrawTransformWidgets(pos, rot, scale))
			{
				transform->SetPosition(pos);
				transform->SetRotation(rot);
				transform->SetScale(scale);
				transform->ResetInterpolationHistory();
				if (auto* cam = obj.TryGetComponent<CameraComponent>())
					cam->ResetInterpolationHistory();
			}
		}

		if (auto* cam = obj.TryGetComponent<CameraComponent>())
		{
			float aperture = cam->aperture;
			float shutterSpeed = cam->shutterSpeed;
			float iso = cam->iso;
			float evComp = cam->evCompensation;
			if (DrawCameraWidgets(aperture, shutterSpeed, iso, evComp, cam->GetEV100(), cam->GetExposure()))
				cam->SetPhysicalExposure(aperture, shutterSpeed, iso, evComp);
		}

		if (auto* dirLight = obj.TryGetComponent<DirectionalLightComponent>())
		{
			Vector3 direction = dirLight->direction;
			Vector3 color = dirLight->color;
			float	lux = dirLight->illuminanceLux;
			if (DrawDirectionalLightWidgets(direction, color, lux))
			{
				dirLight->direction = direction;
				dirLight->color = color;
				dirLight->illuminanceLux = lux;
				dirLight->ResetInterpolationHistory();
			}
		}

		if (auto* pointLight = obj.TryGetComponent<PointLightComponent>())
		{
			Vector3 color = pointLight->color;
			float	power = pointLight->luminousPowerLm;
			float	radius = pointLight->radius;
			if (DrawPointLightWidgets(color, power, radius))
			{
				pointLight->color = color;
				pointLight->luminousPowerLm = power;
				pointLight->radius = radius;
			}
		}

		if (const auto* meshComp = obj.TryGetComponent<MeshComponent>())
		{
			DrawMeshInfo(meshComp->meshId, meshComp->materialId, meshComp->textureId);
		}

		// --- Wind System inspector (issue #121) ---
		if (auto* wind = obj.TryGetComponent<WindComponent>())
		{
			DrawWindInspector(*wind, selectedEntity, false);
		}

		// --- Water System inspector (issue #121) ---
		if (obj.TryGetComponent<WaterSystemComponent>())
		{
			DrawWaterInspector();
		}
	}
}

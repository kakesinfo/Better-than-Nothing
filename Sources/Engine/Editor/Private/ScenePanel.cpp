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

#include "Editor/ScenePanel.hpp"
#include <Common/RenderSettings.hpp>
#include <Editor/Editor.hpp>
#include <Editor/Panel.hpp>
#include <Editor/UiTheme.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/WindSystem.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <imgui.h>
#include <string_view>

namespace BetterThanNothing
{
	ScenePanel::ScenePanel() : Panel("Scene") {}

	// Shared icon+color selection based on component flags. Both the snapshot
	// path and the direct scene path compute these flags from their respective
	// data sources, then delegate here to avoid duplicating the priority order.
	static UiTheme::EntityIcon SelectEntityIcon(const bool hasCamera, const bool hasDirLight, const bool hasPointLight, const bool hasSpotLight, const bool hasWind, const bool hasWaterSystem, const bool hasTerrainChunk, const bool hasGrassChunk, const bool hasWaterChunk, const bool hasMesh, const bool hasChildren, ImVec4& outColor)
	{
		const auto& palette = UiTheme::GetPalette();
		if (hasCamera)
		{
			outColor = palette.Accent;
			return UiTheme::EntityIcon::Camera;
		}
		if (hasDirLight)
		{
			outColor = palette.Amber;
			return UiTheme::EntityIcon::DirectionalLight;
		}
		if (hasPointLight)
		{
			outColor = palette.Amber;
			return UiTheme::EntityIcon::PointLight;
		}
		if (hasSpotLight)
		{
			outColor = palette.Amber;
			return UiTheme::EntityIcon::SpotLight;
		}
		if (hasWind)
		{
			outColor = palette.TextSecondary;
			return UiTheme::EntityIcon::Wind;
		}
		if (hasWaterSystem)
		{
			outColor = palette.Accent;
			return UiTheme::EntityIcon::WaterSystem;
		}
		if (hasTerrainChunk)
		{
			outColor = palette.TextMuted;
			return UiTheme::EntityIcon::TerrainChunk;
		}
		if (hasGrassChunk)
		{
			outColor = palette.Success;
			return UiTheme::EntityIcon::GrassChunk;
		}
		if (hasWaterChunk)
		{
			outColor = palette.Accent;
			return UiTheme::EntityIcon::WaterChunk;
		}
		if (hasMesh)
		{
			outColor = palette.Success;
			return UiTheme::EntityIcon::Mesh;
		}
		if (hasChildren)
		{
			outColor = palette.TextMuted;
			return UiTheme::EntityIcon::Folder;
		}
		outColor = palette.TextPrimary;
		return UiTheme::EntityIcon::Entity;
	}

	UiTheme::EntityIcon ScenePanel::GetEntityIcon(const EditorEntitySnapshot* snapshot, SceneObject* obj, const bool hasChildren, ImVec4& outColor)
	{
		if (snapshot)
		{
			return SelectEntityIcon(
				snapshot->hasCamera, snapshot->hasDirectionalLight, snapshot->hasPointLight, snapshot->hasSpotLight, snapshot->hasWind,
				snapshot->hasWaterSystem, snapshot->hasTerrainChunk, snapshot->hasGrassChunk, snapshot->hasWaterChunk,
				snapshot->hasMesh || snapshot->hasModel, hasChildren, outColor
			);
		}

		if (obj)
		{
			return SelectEntityIcon(obj->TryGetComponent<CameraComponent>() != nullptr, obj->TryGetComponent<DirectionalLightComponent>() != nullptr, obj->TryGetComponent<PointLightComponent>() != nullptr, obj->TryGetComponent<SpotLightComponent>() != nullptr, obj->TryGetComponent<WindComponent>() != nullptr, obj->TryGetComponent<WaterSystemComponent>() != nullptr, obj->TryGetComponent<TerrainChunkComponent>() != nullptr, obj->TryGetComponent<GrassChunkComponent>() != nullptr, obj->TryGetComponent<WaterChunkComponent>() != nullptr, obj->TryGetComponent<MeshComponent>() != nullptr || obj->TryGetComponent<ModelComponent>() != nullptr, hasChildren, outColor);
		}

		const auto& palette = UiTheme::GetPalette();
		outColor = palette.TextPrimary;
		return UiTheme::EntityIcon::Entity;
	}

	bool ScenePanel::DrawEntityTreeNode(const entt::entity entity, const std::string_view name, const bool hasChildren, const UiTheme::EntityIcon icon, const ImVec4& iconColor)
	{
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
		if (m_selectedEntity == entity)
			flags |= ImGuiTreeNodeFlags_Selected;
		if (!hasChildren)
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

		const bool opened = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity)), flags, "");

		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			m_selectedEntity = entity;

		if (ImGui::IsItemVisible())
		{
			ImDrawList*	 drawList = ImGui::GetWindowDrawList();
			const ImVec2 itemMin = ImGui::GetItemRectMin();
			const ImVec2 itemMax = ImGui::GetItemRectMax();
			const float	 rowHeight = itemMax.y - itemMin.y;
			const float	 fontSize = ImGui::GetFontSize();
			const float	 paddingX = ImGui::GetStyle().FramePadding.x;

			const float iconSize = fontSize * 0.90f;
			const float iconX = itemMin.x + fontSize + paddingX * 2.0f;
			const float iconY = itemMin.y + (rowHeight - iconSize) * 0.5f;

			UiTheme::DrawEntityIcon(drawList, ImVec2(iconX, iconY), iconSize, icon, iconColor);

			const ImVec2 textPos(iconX + iconSize + 6.0f, itemMin.y + (rowHeight - fontSize) * 0.5f);
			drawList->AddText(textPos, ImGui::ColorConvertFloat4ToU32(UiTheme::GetPalette().TextPrimary), name.data(), name.data() + name.size());
		}

		return opened;
	}

	void ScenePanel::DrawEntityNode(Scene* scene, const entt::entity entity)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;

		if (snapshot)
		{
			const EditorEntitySnapshot* node = snapshot->Find(entity);
			if (!node)
				return;

			// Avoid std::string copy: use string_view directly into the snapshot
			// name, with a stack buffer only for the fallback case.
			char			 fallbackName[32];
			std::string_view name;
			if (!node->name.empty())
			{
				name = node->name;
			}
			else
			{
				const int len = std::snprintf(fallbackName, sizeof(fallbackName), "Entity_%u", static_cast<uint32_t>(entity));
				name = std::string_view(fallbackName, static_cast<size_t>(len));
			}
			const bool		  hasChildren = !node->children.empty();

			ImVec4					  iconColor;
			const UiTheme::EntityIcon icon = GetEntityIcon(node, nullptr, hasChildren, iconColor);

			const bool opened = DrawEntityTreeNode(entity, name, hasChildren, icon, iconColor);

			if (hasChildren && opened)
			{
				for (const entt::entity child : node->children)
					DrawEntityNode(scene, child);
				ImGui::TreePop();
			}
			return;
		}

		if (!scene)
			return;

		SceneObject obj = scene->GetObject(entity);
		if (!obj.IsValid())
			return;

		// Avoid std::string copy: use string_view directly into the component
		// name, with a stack buffer only for the fallback case.
		char			 fallbackName[32];
		std::string_view name;
		if (const auto* nameComp = obj.TryGetComponent<NameComponent>(); nameComp && !nameComp->name.empty())
		{
			name = nameComp->name;
		}
		else
		{
			const int len = std::snprintf(fallbackName, sizeof(fallbackName), "Entity_%u", static_cast<uint32_t>(entity));
			name = std::string_view(fallbackName, static_cast<size_t>(len));
		}

		const auto* hierarchy = obj.TryGetComponent<HierarchyComponent>();
		const bool	hasChildren = hierarchy && hierarchy->firstChild != entt::null;

		ImVec4					  iconColor;
		const UiTheme::EntityIcon icon = GetEntityIcon(nullptr, &obj, hasChildren, iconColor);

		const bool opened = DrawEntityTreeNode(entity, name, hasChildren, icon, iconColor);

		if (hasChildren && opened)
		{
			entt::entity child = hierarchy->firstChild;
			while (child != entt::null)
			{
				entt::entity nextSibling = entt::null;
				if (const auto* childHierarchy = scene->GetRegistry().try_get<HierarchyComponent>(child))
					nextSibling = childHierarchy->nextSibling;

				DrawEntityNode(scene, child);
				child = nextSibling;
			}
			ImGui::TreePop();
		}
	}

	void ScenePanel::DrawWindInspector(WindComponent& wind, const entt::entity entity, const bool enqueueCommands)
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

	void ScenePanel::DrawWaterInspector()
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

	void ScenePanel::DrawInspector(Scene* scene)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;

		UiTheme::SectionHeader("Inspector");

		if (m_selectedEntity == entt::null)
		{
			ImGui::TextDisabled("No entity selected.");
			ImGui::TextDisabled("Click an entity in the hierarchy above.");
			return;
		}

		if (snapshot && m_ownerEditor)
		{
			const EditorEntitySnapshot* node = snapshot->Find(m_selectedEntity);
			if (!node)
			{
				m_selectedEntity = entt::null;
				ImGui::TextDisabled("No entity selected.");
				return;
			}

			const entt::entity entity = m_selectedEntity;

			if (!node->name.empty())
				ImGui::Text("Name: %s", node->name.c_str());

			// Hide Transform for pure data/system entities (WindSystem, WaterSystem)
			const bool isSystemEntity = node->hasWind || node->hasWaterSystem;
			if (node->hasTransform && !isSystemEntity)
			{
				float pos[3] = {node->position.GetX(), node->position.GetY(), node->position.GetZ()};
				if (ImGui::DragFloat3("Position", pos, 0.05f))
				{
					const Vector3 newPos(pos[0], pos[1], pos[2]);
					m_ownerEditor->EnqueueSceneCommand([entity, newPos](Scene& s) {
						if (s.GetRegistry().valid(entity))
						{
							if (auto* t = s.GetRegistry().try_get<TransformComponent>(entity))
							{
								t->SetPosition(newPos);
								t->ResetInterpolationHistory();
							}
							if (auto* cam = s.GetRegistry().try_get<CameraComponent>(entity))
								cam->ResetInterpolationHistory();
						}
					});
				}

				float scale[3] = {node->scale.GetX(), node->scale.GetY(), node->scale.GetZ()};
				if (ImGui::DragFloat3("Scale", scale, 0.01f))
				{
					const Vector3 newScale(scale[0], scale[1], scale[2]);
					m_ownerEditor->EnqueueSceneCommand([entity, newScale](Scene& s) {
						if (s.GetRegistry().valid(entity))
						{
							if (auto* t = s.GetRegistry().try_get<TransformComponent>(entity))
							{
								t->SetScale(newScale);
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
				UiTheme::SectionHeader("Camera");
				float aperture = node->aperture;
				float shutterDenom = 1.0f / node->shutterSpeed;
				float iso = node->iso;
				float evComp = node->evCompensation;

				bool exposureChanged = false;
				exposureChanged |= UiTheme::LabelSliderFloat("Aperture", &aperture, 1.4f, 22.0f, "f/%.1f");
				exposureChanged |= UiTheme::LabelSliderFloat("Shutter", &shutterDenom, 1.0f, 4000.0f, "1/%.0f s", 180.0f, ImGuiSliderFlags_Logarithmic);
				exposureChanged |= UiTheme::LabelSliderFloat("ISO", &iso, 50.0f, 6400.0f, "%.0f", 180.0f, ImGuiSliderFlags_Logarithmic);
				exposureChanged |= UiTheme::LabelSliderFloat("EV Comp", &evComp, -5.0f, 5.0f, "%+.2f EV");
				if (exposureChanged)
				{
					const float newShutter = 1.0f / shutterDenom;
					m_ownerEditor->EnqueueSceneCommand([entity, aperture, newShutter, iso, evComp](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* cam = s.GetRegistry().try_get<CameraComponent>(entity))
								cam->SetPhysicalExposure(aperture, newShutter, iso, evComp);
					});
				}

				ImGui::TextDisabled("EV100: %.2f  (Pre-Exp: %.2e)", node->ev100, node->exposure);

				auto enqueuePreset = [this, entity](const float a, const float sh, const float i, const float ev) {
					m_ownerEditor->EnqueueSceneCommand([entity, a, sh, i, ev](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* cam = s.GetRegistry().try_get<CameraComponent>(entity))
								cam->SetPhysicalExposure(a, sh, i, ev);
					});
				};
				UiTheme::SectionHeader("Presets");
				if (ImGui::SmallButton("Sunny 16"))
					enqueuePreset(16.0f, 1.0f / 125.0f, 100.0f, 0.0f);
				ImGui::SameLine();
				if (ImGui::SmallButton("Courtyard"))
					enqueuePreset(11.0f, 1.0f / 125.0f, 100.0f, 0.0f);
				ImGui::SameLine();
				if (ImGui::SmallButton("Indoor"))
					enqueuePreset(2.8f, 1.0f / 60.0f, 400.0f, 0.0f);
			}

			if (node->hasDirectionalLight)
			{
				UiTheme::SectionHeader("Directional Light");
				float dir[3] = {node->dirLightDirection.GetX(), node->dirLightDirection.GetY(), node->dirLightDirection.GetZ()};
				if (ImGui::DragFloat3("Direction", dir, 0.02f))
				{
					const Vector3 newDir = Vector3(dir[0], dir[1], dir[2]).Normalized();
					m_ownerEditor->EnqueueSceneCommand([entity, newDir](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<DirectionalLightComponent>(entity))
							{
								l->direction = newDir;
								l->ResetInterpolationHistory();
							}
					});
				}

				float color[3] = {node->dirLightColor.GetX(), node->dirLightColor.GetY(), node->dirLightColor.GetZ()};
				if (ImGui::ColorEdit3("Color", color))
				{
					const Vector3 newColor(color[0], color[1], color[2]);
					m_ownerEditor->EnqueueSceneCommand([entity, newColor](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<DirectionalLightComponent>(entity))
								l->color = newColor;
					});
				}

				float lux = node->dirLightIlluminanceLux;
				if (ImGui::DragFloat("Illuminance", &lux, 500.0f, 0.0f, 150000.0f, "%.0f lx"))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, lux](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<DirectionalLightComponent>(entity))
								l->illuminanceLux = lux;
					});
				}
				auto enqueueLux = [this, entity](const float val) {
					m_ownerEditor->EnqueueSceneCommand([entity, val](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<DirectionalLightComponent>(entity))
								l->illuminanceLux = val;
					});
				};
				if (ImGui::SmallButton("Sun 100k"))
					enqueueLux(100000.0f);
				ImGui::SameLine();
				if (ImGui::SmallButton("Overcast 15k"))
					enqueueLux(15000.0f);
				ImGui::SameLine();
				if (ImGui::SmallButton("Sunset 3k"))
					enqueueLux(3000.0f);
				ImGui::SameLine();
				if (ImGui::SmallButton("Moon 0.25"))
					enqueueLux(0.25f);
			}

			if (node->hasPointLight)
			{
				UiTheme::SectionHeader("Point Light");
				float color[3] = {node->pointLightColor.GetX(), node->pointLightColor.GetY(), node->pointLightColor.GetZ()};
				if (ImGui::ColorEdit3("Color", color))
				{
					const Vector3 newColor(color[0], color[1], color[2]);
					m_ownerEditor->EnqueueSceneCommand([entity, newColor](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<PointLightComponent>(entity))
								l->color = newColor;
					});
				}

				float power = node->pointLightPowerLm;
				if (ImGui::DragFloat("Power", &power, 100.0f, 0.0f, 500000.0f, "%.0f lm"))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, power](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<PointLightComponent>(entity))
								l->luminousPowerLm = power;
					});
				}
				float radius = node->pointLightRadius;
				if (ImGui::DragFloat("Radius", &radius, 0.5f, 0.5f, 200.0f, "%.1f m"))
				{
					m_ownerEditor->EnqueueSceneCommand([entity, radius](Scene& s) {
						if (s.GetRegistry().valid(entity))
							if (auto* l = s.GetRegistry().try_get<PointLightComponent>(entity))
								l->radius = radius;
					});
				}
				const float candela = node->pointLightPowerLm / (4.0f * 3.14159265359f);
				ImGui::TextDisabled("Intensity: %.1f cd", candela);
			}

			if (node->hasMesh)
			{
				UiTheme::SectionHeader("Mesh");
				ImGui::Text("Mesh ID: %llu", static_cast<unsigned long long>(node->meshId));
				ImGui::Text("Material ID: %llu", static_cast<unsigned long long>(node->materialId));
				ImGui::Text("Texture ID: %llu", static_cast<unsigned long long>(node->textureId));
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

		if (!scene || m_selectedEntity == entt::null || !scene->GetRegistry().valid(m_selectedEntity))
		{
			m_selectedEntity = entt::null;
			return;
		}

		const SceneObject obj = scene->GetObject(m_selectedEntity);

		if (const auto* nameComp = obj.TryGetComponent<NameComponent>())
			ImGui::Text("Name: %s", nameComp->name.c_str());

		// Hide Transform for pure data/system entities (WindSystem, WaterSystem)
		const bool isSystemEntity = obj.TryGetComponent<WindComponent>() != nullptr || obj.TryGetComponent<WaterSystemComponent>() != nullptr;
		if (auto* transform = obj.TryGetComponent<TransformComponent>(); transform && !isSystemEntity)
		{
			float pos[3] = {transform->position.GetX(), transform->position.GetY(), transform->position.GetZ()};
			if (ImGui::DragFloat3("Position", pos, 0.05f))
			{
				transform->SetPosition(pos[0], pos[1], pos[2]);
				transform->ResetInterpolationHistory();
				if (auto* cam = obj.TryGetComponent<CameraComponent>())
					cam->ResetInterpolationHistory();
			}

			float scale[3] = {transform->scale.GetX(), transform->scale.GetY(), transform->scale.GetZ()};
			if (ImGui::DragFloat3("Scale", scale, 0.01f))
			{
				transform->SetScale(Vector3(scale[0], scale[1], scale[2]));
				transform->ResetInterpolationHistory();
				if (auto* cam = obj.TryGetComponent<CameraComponent>())
					cam->ResetInterpolationHistory();
			}
		}

		if (auto* cam = obj.TryGetComponent<CameraComponent>())
		{
			UiTheme::SectionHeader("Camera");
			float aperture = cam->aperture;
			float shutterDenom = 1.0f / cam->shutterSpeed;
			float iso = cam->iso;
			float evComp = cam->evCompensation;

			bool exposureChanged = false;
			exposureChanged |= UiTheme::LabelSliderFloat("Aperture", &aperture, 1.4f, 22.0f, "f/%.1f");
			exposureChanged |= UiTheme::LabelSliderFloat("Shutter", &shutterDenom, 1.0f, 4000.0f, "1/%.0f s", 180.0f, ImGuiSliderFlags_Logarithmic);
			exposureChanged |= UiTheme::LabelSliderFloat("ISO", &iso, 50.0f, 6400.0f, "%.0f", 180.0f, ImGuiSliderFlags_Logarithmic);
			exposureChanged |= UiTheme::LabelSliderFloat("EV Comp", &evComp, -5.0f, 5.0f, "%+.2f EV");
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

		if (auto* dirLight = obj.TryGetComponent<DirectionalLightComponent>())
		{
			UiTheme::SectionHeader("Directional Light");
			float dir[3] = {dirLight->direction.GetX(), dirLight->direction.GetY(), dirLight->direction.GetZ()};
			if (ImGui::DragFloat3("Direction", dir, 0.02f))
			{
				dirLight->direction = Vector3(dir[0], dir[1], dir[2]).Normalized();
				dirLight->ResetInterpolationHistory();
			}

			float color[3] = {dirLight->color.GetX(), dirLight->color.GetY(), dirLight->color.GetZ()};
			if (ImGui::ColorEdit3("Color", color))
				dirLight->color = Vector3(color[0], color[1], color[2]);

			ImGui::DragFloat("Illuminance", &dirLight->illuminanceLux, 500.0f, 0.0f, 150000.0f, "%.0f lx");
			if (ImGui::SmallButton("Sun 100k"))
				dirLight->illuminanceLux = 100000.0f;
			ImGui::SameLine();
			if (ImGui::SmallButton("Overcast 15k"))
				dirLight->illuminanceLux = 15000.0f;
			ImGui::SameLine();
			if (ImGui::SmallButton("Sunset 3k"))
				dirLight->illuminanceLux = 3000.0f;
			ImGui::SameLine();
			if (ImGui::SmallButton("Moon 0.25"))
				dirLight->illuminanceLux = 0.25f;
		}

		if (auto* pointLight = obj.TryGetComponent<PointLightComponent>())
		{
			UiTheme::SectionHeader("Point Light");
			float color[3] = {pointLight->color.GetX(), pointLight->color.GetY(), pointLight->color.GetZ()};
			if (ImGui::ColorEdit3("Color", color))
				pointLight->color = Vector3(color[0], color[1], color[2]);

			ImGui::DragFloat("Power", &pointLight->luminousPowerLm, 100.0f, 0.0f, 500000.0f, "%.0f lm");
			ImGui::DragFloat("Radius", &pointLight->radius, 0.5f, 0.5f, 200.0f, "%.1f m");
			const float candela = pointLight->luminousPowerLm / (4.0f * 3.14159265359f);
			ImGui::TextDisabled("Intensity: %.1f cd", candela);
		}

		if (const auto* meshComp = obj.TryGetComponent<MeshComponent>())
		{
			UiTheme::SectionHeader("Mesh");
			ImGui::Text("Mesh ID: %llu", static_cast<unsigned long long>(meshComp->meshId));
			ImGui::Text("Material ID: %llu", static_cast<unsigned long long>(meshComp->materialId));
			ImGui::Text("Texture ID: %llu", static_cast<unsigned long long>(meshComp->textureId));
		}

		// --- Wind System inspector (issue #121) ---
		if (auto* wind = obj.TryGetComponent<WindComponent>())
		{
			DrawWindInspector(*wind, m_selectedEntity, false);
		}

		// --- Water System inspector (issue #121) ---
		if (obj.TryGetComponent<WaterSystemComponent>())
		{
			DrawWaterInspector();
		}
	}

	void ScenePanel::OnRender(Scene* scene)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;
		if (!snapshot && !scene)
			return;

		UiTheme::SectionHeader("Hierarchy");
		// Always reserve ~45% of the panel height for the inspector below,
		// even when no entity is selected (inspector is always visible).
		const float hierarchyHeight = ImGui::GetContentRegionAvail().y * 0.55f;
		if (ImGui::BeginChild("SceneHierarchy", ImVec2(0.0f, hierarchyHeight), false))
		{
			if (snapshot)
			{
				for (const entt::entity entity : snapshot->rootEntities)
					DrawEntityNode(scene, entity);
			}
			else if (scene)
			{
				for (const entt::entity entity : scene->GetView<NameComponent>())
				{
					const auto* hierarchy = scene->GetRegistry().try_get<HierarchyComponent>(entity);
					if (hierarchy && hierarchy->parent != entt::null)
						continue;

					DrawEntityNode(scene, entity);
				}
			}
		}
		ImGui::EndChild();

		DrawInspector(scene);
	}
}

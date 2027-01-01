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
#include <Editor/Editor.hpp>
#include <Editor/Panel.hpp>
#include <Editor/UiTheme.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	ScenePanel::ScenePanel() : Panel("Scene Panel") {}

	UiTheme::EntityIcon ScenePanel::GetEntityIcon(const EditorEntitySnapshot* snapshot, SceneObject* obj, const bool hasChildren, ImVec4& outColor)
	{
		const auto& palette = UiTheme::GetPalette();

		// Snapshot path
		if (snapshot)
		{
			if (snapshot->hasCamera)												 { outColor = palette.Accent;		 return UiTheme::EntityIcon::Camera; }
			if (snapshot->hasDirectionalLight)										 { outColor = palette.Amber;		 return UiTheme::EntityIcon::DirectionalLight; }
			if (snapshot->hasPointLight)											 { outColor = palette.Amber;		 return UiTheme::EntityIcon::PointLight; }
			if (snapshot->hasSpotLight)												 { outColor = palette.Amber;		 return UiTheme::EntityIcon::SpotLight; }
			if (snapshot->hasWind)													 { outColor = palette.TextSecondary; return UiTheme::EntityIcon::Wind; }
			if (snapshot->hasWaterSystem)											 { outColor = palette.Accent;		 return UiTheme::EntityIcon::WaterSystem; }
			if (snapshot->hasTerrainChunk)											 { outColor = palette.TextMuted;	 return UiTheme::EntityIcon::TerrainChunk; }
			if (snapshot->hasGrassChunk)											 { outColor = palette.Success;		 return UiTheme::EntityIcon::GrassChunk; }
			if (snapshot->hasWaterChunk)											 { outColor = palette.Accent;		 return UiTheme::EntityIcon::WaterChunk; }
			if (snapshot->hasMesh || snapshot->hasModel)							 { outColor = palette.Success;		 return UiTheme::EntityIcon::Mesh; }
			if (hasChildren)														 { outColor = palette.TextMuted;	 return UiTheme::EntityIcon::Folder; }
			outColor = palette.TextPrimary;
			return UiTheme::EntityIcon::Entity;
		}

		// Direct scene path
		if (obj)
		{
			if (obj->TryGetComponent<CameraComponent>())											 { outColor = palette.Accent;		 return UiTheme::EntityIcon::Camera; }
			if (obj->TryGetComponent<DirectionalLightComponent>())									 { outColor = palette.Amber;		 return UiTheme::EntityIcon::DirectionalLight; }
			if (obj->TryGetComponent<PointLightComponent>())										 { outColor = palette.Amber;		 return UiTheme::EntityIcon::PointLight; }
			if (obj->TryGetComponent<SpotLightComponent>())											 { outColor = palette.Amber;		 return UiTheme::EntityIcon::SpotLight; }
			if (obj->TryGetComponent<WindComponent>())												 { outColor = palette.TextSecondary; return UiTheme::EntityIcon::Wind; }
			if (obj->TryGetComponent<WaterSystemComponent>())										 { outColor = palette.Accent;		 return UiTheme::EntityIcon::WaterSystem; }
			if (obj->TryGetComponent<TerrainChunkComponent>())										 { outColor = palette.TextMuted;	 return UiTheme::EntityIcon::TerrainChunk; }
			if (obj->TryGetComponent<GrassChunkComponent>())										 { outColor = palette.Success;		 return UiTheme::EntityIcon::GrassChunk; }
			if (obj->TryGetComponent<WaterChunkComponent>())										 { outColor = palette.Accent;		 return UiTheme::EntityIcon::WaterChunk; }
			if (obj->TryGetComponent<MeshComponent>() || obj->TryGetComponent<ModelComponent>())	 { outColor = palette.Success;		 return UiTheme::EntityIcon::Mesh; }
			if (hasChildren)																		 { outColor = palette.TextMuted;	 return UiTheme::EntityIcon::Folder; }
		}

		outColor = palette.TextPrimary;
		return UiTheme::EntityIcon::Entity;
	}

	bool ScenePanel::DrawEntityTreeNode(const entt::entity entity, const std::string& name, const bool hasChildren, const UiTheme::EntityIcon icon, const ImVec4& iconColor)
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
			drawList->AddText(textPos, ImGui::ColorConvertFloat4ToU32(UiTheme::GetPalette().TextPrimary), name.c_str());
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

			const std::string name = !node->name.empty() ? node->name : ("Entity_" + std::to_string(static_cast<uint32_t>(entity)));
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

		std::string name;
		if (const auto* nameComp = obj.TryGetComponent<NameComponent>(); nameComp && !nameComp->name.empty())
			name = nameComp->name;
		else
			name = "Entity_" + std::to_string(static_cast<uint32_t>(entity));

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

	void ScenePanel::DrawInspector(Scene* scene)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;

		if (snapshot && m_ownerEditor)
		{
			const EditorEntitySnapshot* node = snapshot->Find(m_selectedEntity);
			if (!node)
			{
				m_selectedEntity = entt::null;
				return;
			}

			const entt::entity entity = m_selectedEntity;

			UiTheme::SectionHeader("Inspector");
			if (!node->name.empty())
				ImGui::Text("Name: %s", node->name.c_str());

			if (node->hasTransform)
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
			return;
		}

		if (!scene || m_selectedEntity == entt::null || !scene->GetRegistry().valid(m_selectedEntity))
		{
			m_selectedEntity = entt::null;
			return;
		}

		const SceneObject obj = scene->GetObject(m_selectedEntity);

		UiTheme::SectionHeader("Inspector");
		if (const auto* nameComp = obj.TryGetComponent<NameComponent>())
			ImGui::Text("Name: %s", nameComp->name.c_str());

		if (auto* transform = obj.TryGetComponent<TransformComponent>())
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
	}

	void ScenePanel::OnRender(Scene* scene)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;
		if (!snapshot && !scene)
			return;

		UiTheme::SectionHeader("Hierarchy");
		const float hierarchyHeight = m_selectedEntity != entt::null ? ImGui::GetContentRegionAvail().y * 0.55f : 0.0f;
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

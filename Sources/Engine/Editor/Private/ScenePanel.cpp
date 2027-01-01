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

#include "Editor/ScenePanel.hpp"
#include <Editor/Editor.hpp>
#include <Editor/Panel.hpp>
#include <Editor/UiTheme.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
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
		const entt::entity selectedEntity = m_ownerEditor ? m_ownerEditor->GetSelectedEntity() : entt::null;

		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
		if (selectedEntity == entity)
			flags |= ImGuiTreeNodeFlags_Selected;
		if (!hasChildren)
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

		const bool opened = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(entity)), flags, "");

		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen() && m_ownerEditor)
			m_ownerEditor->SetSelectedEntity(entity);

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

	void ScenePanel::OnRender(Scene* scene)
	{
		const EditorSceneSnapshot* snapshot = m_ownerEditor ? m_ownerEditor->GetActiveUiSceneSnapshot() : nullptr;
		if (!snapshot && !scene)
			return;

		UiTheme::SectionHeader("Hierarchy");
		if (ImGui::BeginChild("SceneHierarchy", ImVec2(0.0f, 0.0f), false))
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
	}
}

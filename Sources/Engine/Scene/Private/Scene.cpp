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

#include "Scene/Scene.hpp"
#include "Scene/SceneObject.hpp"
#include "Scene/SceneObject_Components.hpp"
#include "Scene/System/HierarchySystem.hpp"
#include <ResourceManager/ResourceManager.hpp>
#include <filesystem>
#include <functional>
#include <vector>

namespace BetterThanNothing
{
	void SceneObject::SetParent(const SceneObject& parent) const
	{
		if (m_scene && IsValid())
			m_scene->SetParent(m_entity, parent.GetEntity());
	}

	void SceneObject::RemoveParent() const
	{
		if (m_scene && IsValid())
			m_scene->RemoveParent(m_entity);
	}

	SceneObject SceneObject::GetParent() const
	{
		if (!m_scene || !IsValid())
			return {};

		if (const auto* hierarchy = TryGetComponent<HierarchyComponent>(); hierarchy && hierarchy->parent != entt::null)
			return m_scene->GetObject(hierarchy->parent);

		return {};
	}

	bool SceneObject::HasChildren() const
	{
		if (const auto* hierarchy = TryGetComponent<HierarchyComponent>())
			return hierarchy->firstChild != entt::null;
		return false;
	}

	void SceneObject::Destroy()
	{
		if (m_scene && IsValid())
		{
			m_scene->DestroyEntity(m_entity);
			m_entity = entt::null;
		}
	}

	Scene::Scene(ResourceManager* resourceManager) : m_resourceManager(resourceManager)
	{
	}

	Scene::~Scene() = default;

	std::unique_ptr<Scene> Scene::Create(ResourceManager* resourceManager)
	{
		return std::make_unique<Scene>(resourceManager);
	}

	SceneObject Scene::InitCamera(const float fov, const float nearPlane, const float farPlane)
	{
		// Destroy the previous entity even if its camera components were removed.
		if (m_cameraEntity != entt::null && m_registry.valid(m_cameraEntity))
			DestroyEntity(m_cameraEntity);

		SceneObject camera = CreateObject("Camera");
		auto&		cameraComp = camera.AddComponent<CameraComponent>();
		cameraComp.fov = fov;
		cameraComp.nearPlane = nearPlane;
		cameraComp.farPlane = farPlane;
		m_cameraEntity = camera.GetEntity();
		return camera;
	}

	SceneObject Scene::GetCamera()
	{
		if (!HasCamera())
			return {};
		return GetObject(m_cameraEntity);
	}

	bool Scene::HasCamera() const
	{
		if (m_cameraEntity == entt::null || !m_registry.valid(m_cameraEntity))
			return false;

		// The entity must still be a usable camera: RenderFrame and CameraSystem
		// require both components, which callers may remove independently.
		return m_registry.all_of<CameraComponent>(m_cameraEntity) && m_registry.all_of<TransformComponent>(m_cameraEntity);
	}

	SceneObject Scene::CreateObject(const std::string_view name)
	{
		const entt::entity entity = m_registry.create();
		auto&			   nameComp = m_registry.emplace<NameComponent>(entity);
		nameComp.name = name.empty() ? ("Entity_" + std::to_string(static_cast<uint32_t>(entity))) : std::string(name);
		m_registry.emplace<TransformComponent>(entity);
		m_registry.emplace<HierarchyComponent>(entity);

		return GetObject(entity);
	}

	SceneObject Scene::GetObject(const entt::entity entity)
	{
		return SceneObject(this, &m_registry, entity);
	}

	void Scene::DestroyObject(const SceneObject& object)
	{
		if (object.IsValid())
			DestroyEntity(object.GetEntity());
	}

	void Scene::DestroyEntity(const entt::entity entity)
	{
		HierarchySystem::DestroyEntity(m_registry, entity, &m_cameraEntity);
	}

	bool Scene::IsDescendantOf(const entt::entity entity, const entt::entity potentialAncestor) const
	{
		return HierarchySystem::IsDescendantOf(m_registry, entity, potentialAncestor);
	}

	void Scene::SetParent(const entt::entity child, const entt::entity parent)
	{
		HierarchySystem::SetParent(m_registry, child, parent);
	}

	void Scene::RemoveParent(const entt::entity child)
	{
		HierarchySystem::RemoveParent(m_registry, child);
	}

	SceneObject Scene::LoadModel(const std::string& path, const bool preTransform, const float lightIntensityScale)
	{
		const std::string	 filename = std::filesystem::path(path).filename().string();
		const ResourceId	 modelId = m_resourceManager->LoadModel(path, preTransform, lightIntensityScale);
		const ModelResource* model = m_resourceManager->GetModelData(modelId);

		SceneObject root = CreateObject(filename);
		auto&		modelComp = root.AddComponent<ModelComponent>();
		modelComp.modelId = modelId;
		modelComp.path = path;
		modelComp.preTransform = preTransform;

		std::function<void(uint32_t, entt::entity)> spawnNode = [&](const uint32_t nodeIdx, const entt::entity parentEntity) {
			if (nodeIdx >= model->nodes.size())
				return;

			const auto&		  nodeRes = model->nodes[nodeIdx];
			const std::string nodeName = nodeRes.name.empty() ? (filename + "_node_" + std::to_string(nodeIdx)) : nodeRes.name;

			SceneObject nodeObj = CreateObject(nodeName);
			nodeObj.GetTransform().SetLocalMatrix(nodeRes.localTransform);
			SetParent(nodeObj.GetEntity(), parentEntity);

			if (nodeRes.meshIndices.size() == 1)
			{
				const uint32_t meshIdx = nodeRes.meshIndices[0];
				if (meshIdx < model->meshes.size())
				{
					const auto& meshRes = model->meshes[meshIdx];
					auto&		meshComp = nodeObj.AddComponent<MeshComponent>();
					meshComp.meshId = meshRes.id;
					meshComp.materialId = meshRes.materialId;
					meshComp.textureId = meshRes.textureId;
				}
			}
			else if (nodeRes.meshIndices.size() > 1)
			{
				for (size_t i = 0; i < nodeRes.meshIndices.size(); ++i)
				{
					const uint32_t meshIdx = nodeRes.meshIndices[i];
					if (meshIdx >= model->meshes.size())
						continue;

					const auto& meshRes = model->meshes[meshIdx];
					SceneObject primObj = CreateObject(nodeName + "_prim_" + std::to_string(i));
					SetParent(primObj.GetEntity(), nodeObj.GetEntity());

					auto& meshComp = primObj.AddComponent<MeshComponent>();
					meshComp.meshId = meshRes.id;
					meshComp.materialId = meshRes.materialId;
					meshComp.textureId = meshRes.textureId;
				}
			}

			if (nodeRes.light.has_value())
			{
				const auto& lightRes = nodeRes.light.value();
				if (lightRes.type == EModelLightType::Directional)
				{
					auto& light = nodeObj.AddComponent<DirectionalLightComponent>();
					light.direction = lightRes.direction;
					light.color = lightRes.color;
					light.illuminanceLux = lightRes.illuminanceLux;
				}
				else if (lightRes.type == EModelLightType::Spot)
				{
					// The spot position and emission direction come from this node's
					// world transform (position + -Z axis), evaluated at upload time.
					auto& light = nodeObj.AddComponent<SpotLightComponent>();
					light.color = lightRes.color;
					light.luminousPowerLm = lightRes.luminousPowerLm;
					light.radius = lightRes.radius;
					light.innerConeAngle = lightRes.innerConeAngle;
					light.outerConeAngle = lightRes.outerConeAngle;
				}
				else
				{
					// The point light position comes from this node's world transform.
					auto& light = nodeObj.AddComponent<PointLightComponent>();
					light.color = lightRes.color;
					light.luminousPowerLm = lightRes.luminousPowerLm;
					light.radius = lightRes.radius;
				}
			}

			for (const uint32_t childNodeIdx : nodeRes.children)
				spawnNode(childNodeIdx, nodeObj.GetEntity());
		};

		if (!model->rootNodes.empty())
		{
			for (const uint32_t rootNodeIdx : model->rootNodes)
				spawnNode(rootNodeIdx, root.GetEntity());
		}
		else
		{
			// Fallback for models without explicit node hierarchy
			for (size_t i = 0; i < model->meshes.size(); ++i)
			{
				const auto& meshRes = model->meshes[i];
				SceneObject child = CreateObject(filename + "_mesh_" + std::to_string(i));
				SetParent(child.GetEntity(), root.GetEntity());

				auto& meshComp = child.AddComponent<MeshComponent>();
				meshComp.meshId = meshRes.id;
				meshComp.materialId = meshRes.materialId;
				meshComp.textureId = meshRes.textureId;
			}
		}

		return root;
	}

	SceneObject Scene::SetDirectionalLight(const DirectionalLightData& data, const std::string_view name)
	{
		const auto view = m_registry.view<DirectionalLightComponent>();
		if (view.begin() != view.end())
		{
			const entt::entity entity = *view.begin();
			auto&			   light = view.get<DirectionalLightComponent>(entity);
			light.direction = data.revDirection;
			light.prevDirection = data.revDirection;
			light.hasPrevState = true;
			light.color = data.color;
			light.illuminanceLux = data.illuminanceLux;
			return GetObject(entity);
		}

		SceneObject obj = CreateObject(name);
		auto&		light = obj.AddComponent<DirectionalLightComponent>();
		light.direction = data.revDirection;
		light.prevDirection = data.revDirection;
		light.hasPrevState = true;
		light.color = data.color;
		light.illuminanceLux = data.illuminanceLux;
		return obj;
	}

	SceneObject Scene::AddPointLight(const LightData& data, const std::string_view name)
	{
		const std::string lightName = (name == "Point Light") ? ("Point Light " + std::to_string(++m_pointLightCounter)) : std::string(name);
		SceneObject		  obj = CreateObject(lightName);
		obj.GetTransform().SetPosition(data.position);

		auto& light = obj.AddComponent<PointLightComponent>();
		light.color = data.color;
		light.luminousPowerLm = data.luminousPowerLm;
		light.radius = data.radius;
		return obj;
	}
}

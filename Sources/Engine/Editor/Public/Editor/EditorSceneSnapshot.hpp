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

#pragma once

#include <Common/ResourceId.hpp>
#include <Math/Vector3.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <entt/entt.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace BetterThanNothing
{
	struct EditorEntitySnapshot
	{
		entt::entity			  entity = entt::null;
		std::string				  name;
		entt::entity			  parent = entt::null;
		std::vector<entt::entity> children;

		bool	hasTransform = false;
		Vector3 position = Vector3::Zero;
		Vector3 scale = Vector3::One;

		bool  hasCamera = false;
		float aperture = 11.0f;
		float shutterSpeed = 1.0f / 125.0f;
		float iso = 100.0f;
		float evCompensation = 0.0f;
		float ev100 = 0.0f;
		float exposure = 1.0f;

		bool	hasDirectionalLight = false;
		Vector3 dirLightDirection = Vector3(0.0f, -1.0f, 0.0f);
		Vector3 dirLightColor = Vector3::One;
		float	dirLightIlluminanceLux = 0.0f;

		bool	hasPointLight = false;
		Vector3 pointLightColor = Vector3::One;
		float	pointLightPowerLm = 0.0f;
		float	pointLightRadius = 25.0f;

		bool	   hasMesh = false;
		ResourceId meshId = InvalidResourceId;
		ResourceId materialId = InvalidResourceId;
		ResourceId textureId = InvalidResourceId;

		// Component flags for icon detection (issue #121)
		bool hasWind = false;
		bool hasWaterSystem = false;
		bool hasSpotLight = false;
		bool hasModel = false;
		bool hasTerrainChunk = false;
		bool hasGrassChunk = false;
		bool hasWaterChunk = false;
	};

	struct EditorSceneSnapshot
	{
		std::vector<EditorEntitySnapshot>		  entities;
		std::unordered_map<entt::entity, size_t>  entityIndex;
		std::vector<entt::entity>				  rootEntities;
		std::optional<Vector3>					  primaryDirectionalLightDirection;
		entt::entity							  primaryDirectionalLightEntity = entt::null;
		std::optional<WindComponent>			  wind;
		entt::entity							  windEntity = entt::null;
		std::optional<WaterSystemComponent>		  waterSystem;
		entt::entity							  waterSystemEntity = entt::null;

		bool	hasCameraMatrices = false;
		Matrix4 cameraViewMatrix = Matrix4::Identity;
		Vector3 cameraWorldPosition = Vector3::Zero;
		float	cameraFov = 55.0f;
		float	cameraNearPlane = 0.1f;
		float	cameraFarPlane = 1000.0f;

		void Clear() noexcept
		{
			entities.clear();
			entityIndex.clear();
			rootEntities.clear();
			primaryDirectionalLightDirection.reset();
			primaryDirectionalLightEntity = entt::null;
			wind.reset();
			windEntity = entt::null;
			waterSystem.reset();
			waterSystemEntity = entt::null;
			hasCameraMatrices = false;
		}

		[[nodiscard]] const EditorEntitySnapshot* Find(const entt::entity entity) const noexcept
		{
			const auto it = entityIndex.find(entity);
			if (it == entityIndex.end())
				return nullptr;
			return &entities[it->second];
		}
	};

	inline void ExtractEditorSceneSnapshot(const Scene& scene, EditorSceneSnapshot& out)
	{
		out.Clear();
		const auto& registry = scene.GetRegistry();

		if (const auto dirView = scene.GetView<DirectionalLightComponent>(); dirView.begin() != dirView.end())
		{
			const entt::entity e = *dirView.begin();
			out.primaryDirectionalLightEntity = e;
			out.primaryDirectionalLightDirection = dirView.get<DirectionalLightComponent>(e).direction;
		}

		if (const auto windView = scene.GetView<WindComponent>(); windView.begin() != windView.end())
		{
			const entt::entity e = *windView.begin();
			out.windEntity = e;
			out.wind = windView.get<WindComponent>(e);
		}

		if (const auto waterView = scene.GetView<WaterSystemComponent>(); waterView.begin() != waterView.end())
		{
			const entt::entity e = *waterView.begin();
			out.waterSystemEntity = e;
			// Only copy the bodies count — the std::function samplers are not
			// safely copyable across threads. The inspector reads water surface
			// parameters from RenderSettings instead.
			WaterSystemComponent wsCopy{};
			wsCopy.bodies = waterView.get<WaterSystemComponent>(e).bodies;
			out.waterSystem = std::move(wsCopy);
		}

		if (scene.HasCamera())
		{
			if (const auto* cam = registry.try_get<CameraComponent>(scene.GetCameraEntity()))
			{
				out.hasCameraMatrices = true;
				out.cameraViewMatrix = cam->viewMatrix;
				out.cameraWorldPosition = cam->worldPosition;
				out.cameraFov = cam->fov;
				out.cameraNearPlane = cam->nearPlane;
				out.cameraFarPlane = cam->farPlane;
			}
		}

		const auto nameView = scene.GetView<NameComponent>();
		out.entities.reserve(nameView.size());
		for (const entt::entity entity : nameView)
		{
			EditorEntitySnapshot snap{};
			snap.entity = entity;
			snap.name = nameView.get<NameComponent>(entity).name;

			if (const auto* hierarchy = registry.try_get<HierarchyComponent>(entity))
			{
				snap.parent = hierarchy->parent;
				entt::entity child = hierarchy->firstChild;
				while (child != entt::null && registry.valid(child))
				{
					snap.children.push_back(child);
					if (const auto* childHierarchy = registry.try_get<HierarchyComponent>(child))
						child = childHierarchy->nextSibling;
					else
						break;
				}
			}

			if (const auto* transform = registry.try_get<TransformComponent>(entity))
			{
				snap.hasTransform = true;
				snap.position = transform->position;
				snap.scale = transform->scale;
			}

			if (const auto* cam = registry.try_get<CameraComponent>(entity))
			{
				snap.hasCamera = true;
				snap.aperture = cam->aperture;
				snap.shutterSpeed = cam->shutterSpeed;
				snap.iso = cam->iso;
				snap.evCompensation = cam->evCompensation;
				snap.ev100 = cam->GetEV100();
				snap.exposure = cam->GetExposure();
			}

			if (const auto* dirLight = registry.try_get<DirectionalLightComponent>(entity))
			{
				snap.hasDirectionalLight = true;
				snap.dirLightDirection = dirLight->direction;
				snap.dirLightColor = dirLight->color;
				snap.dirLightIlluminanceLux = dirLight->illuminanceLux;
			}

			if (const auto* pointLight = registry.try_get<PointLightComponent>(entity))
			{
				snap.hasPointLight = true;
				snap.pointLightColor = pointLight->color;
				snap.pointLightPowerLm = pointLight->luminousPowerLm;
				snap.pointLightRadius = pointLight->radius;
			}

			if (const auto* meshComp = registry.try_get<MeshComponent>(entity))
			{
				snap.hasMesh = true;
				snap.meshId = meshComp->meshId;
				snap.materialId = meshComp->materialId;
				snap.textureId = meshComp->textureId;
			}

			// Component flags for icon detection (issue #121)
			snap.hasWind = registry.try_get<WindComponent>(entity) != nullptr;
			snap.hasWaterSystem = registry.try_get<WaterSystemComponent>(entity) != nullptr;
			snap.hasSpotLight = registry.try_get<SpotLightComponent>(entity) != nullptr;
			snap.hasModel = registry.try_get<ModelComponent>(entity) != nullptr;
			snap.hasTerrainChunk = registry.try_get<TerrainChunkComponent>(entity) != nullptr;
			snap.hasGrassChunk = registry.try_get<GrassChunkComponent>(entity) != nullptr;
			snap.hasWaterChunk = registry.try_get<WaterChunkComponent>(entity) != nullptr;

			const size_t idx = out.entities.size();
			out.entityIndex[entity] = idx;
			if (snap.parent == entt::null)
				out.rootEntities.push_back(entity);
			out.entities.push_back(std::move(snap));
		}
	}
}

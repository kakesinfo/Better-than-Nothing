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
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <entt/entt.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace BetterThanNothing
{
	class Scene;

	struct EditorEntitySnapshot
	{
		entt::entity			  entity = entt::null;
		std::string				  name;
		entt::entity			  parent = entt::null;
		std::vector<entt::entity> children;

		bool	   hasTransform = false;
		Vector3	   position = Vector3::Zero;
		Quaternion rotation = Quaternion::Identity;
		Vector3	   scale = Vector3::One;
		Matrix4	   worldMatrix = Matrix4::Identity;
		Matrix4	   parentWorldMatrix = Matrix4::Identity;

		bool	hasBounds = false;
		Vector3 boundsMin = Vector3(-0.5f);
		Vector3 boundsMax = Vector3(0.5f);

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

		Vector3 spotLightColor = Vector3::One;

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
		std::vector<EditorEntitySnapshot>		 entities;
		std::unordered_map<entt::entity, size_t> entityIndex;
		std::vector<entt::entity>				 rootEntities;
		std::vector<size_t>						 billboardEntityIndices;
		std::optional<Vector3>					 primaryDirectionalLightDirection;
		entt::entity							 primaryDirectionalLightEntity = entt::null;
		std::optional<WindComponent>			 wind;
		entt::entity							 windEntity = entt::null;

		entt::entity activeCameraEntity = entt::null;
		bool		 hasCameraMatrices = false;
		Matrix4		 cameraViewMatrix = Matrix4::Identity;
		Vector3		 cameraWorldPosition = Vector3::Zero;
		float		 cameraFov = 55.0f;
		float		 cameraNearPlane = 0.1f;
		float		 cameraFarPlane = 1000.0f;

		void Clear() noexcept
		{
			entities.clear();
			entityIndex.clear();
			rootEntities.clear();
			billboardEntityIndices.clear();
			primaryDirectionalLightDirection.reset();
			primaryDirectionalLightEntity = entt::null;
			wind.reset();
			windEntity = entt::null;
			activeCameraEntity = entt::null;
			hasCameraMatrices = false;
		}

		[[nodiscard]] const EditorEntitySnapshot* Find(const entt::entity entity) const noexcept
		{
			const auto it = entityIndex.find(entity);
			if (it == entityIndex.end())
				return nullptr;
			return &entities[it->second];
		}

		[[nodiscard]] EditorEntitySnapshot* FindMutable(const entt::entity entity) noexcept
		{
			const auto it = entityIndex.find(entity);
			if (it == entityIndex.end())
				return nullptr;
			return &entities[it->second];
		}
	};

	void ExtractEditorSceneSnapshot(const Scene& scene, EditorSceneSnapshot& out, entt::entity selectedEntity = entt::null);
}

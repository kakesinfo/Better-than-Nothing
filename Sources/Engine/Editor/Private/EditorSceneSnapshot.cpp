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

#include <Editor/EditorSceneSnapshot.hpp>

#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <Scene/Scene.hpp>
#include <limits>

namespace BetterThanNothing
{
	namespace
	{
		void ExpandBoundsFromChild(
			const Matrix4& childToParentLocal,
			const Vector3& childMin,
			const Vector3& childMax,
			bool&		   hasBounds,
			Vector3&	   outMin,
			Vector3&	   outMax)
		{
			const Vector3 corners[8] = {
				Vector3(childMin.GetX(), childMin.GetY(), childMin.GetZ()),
				Vector3(childMax.GetX(), childMin.GetY(), childMin.GetZ()),
				Vector3(childMin.GetX(), childMax.GetY(), childMin.GetZ()),
				Vector3(childMax.GetX(), childMax.GetY(), childMin.GetZ()),
				Vector3(childMin.GetX(), childMin.GetY(), childMax.GetZ()),
				Vector3(childMax.GetX(), childMin.GetY(), childMax.GetZ()),
				Vector3(childMin.GetX(), childMax.GetY(), childMax.GetZ()),
				Vector3(childMax.GetX(), childMax.GetY(), childMax.GetZ()),
			};

			for (const Vector3& c : corners)
			{
				const Vector3 p = childToParentLocal.TransformPoint(c);
				if (!hasBounds)
				{
					outMin = p;
					outMax = p;
					hasBounds = true;
				}
				else
				{
					outMin = Vector3::Min(outMin, p);
					outMax = Vector3::Max(outMax, p);
				}
			}
		}

		// Traverses descendants of the selected entity directly via the registry
		// and expands aggregate local AABB bounds using the already-cached
		// TransformComponent::inverseWorldMatrix (no matrix inversion needed).
		void ComputeAggregateBoundsForEntity(
			const entt::registry& registry,
			ResourceManager*	  rm,
			const entt::entity	  entity,
			const entt::entity	  rootTarget,
			const Matrix4&		  rootInvWorld,
			bool&				  hasAgg,
			Vector3&			  aggMin,
			Vector3&			  aggMax,
			const uint32_t		  depth = 0u)
		{
			if (depth > 32u || !registry.valid(entity))
				return;

			if (entity != rootTarget)
			{
				if (const auto* meshComp = registry.try_get<MeshComponent>(entity))
				{
					if (const MeshResourceCache* meshData = rm->GetMeshData(meshComp->meshId))
					{
						if (const auto* transform = registry.try_get<TransformComponent>(entity))
						{
							const Matrix4 childToRoot = rootInvWorld * transform->worldMatrix;
							ExpandBoundsFromChild(childToRoot, meshData->boundsMin, meshData->boundsMax, hasAgg, aggMin, aggMax);
						}
					}
				}
			}

			if (const auto* hierarchy = registry.try_get<HierarchyComponent>(entity))
			{
				entt::entity child = hierarchy->firstChild;
				while (child != entt::null && registry.valid(child))
				{
					ComputeAggregateBoundsForEntity(registry, rm, child, rootTarget, rootInvWorld, hasAgg, aggMin, aggMax, depth + 1u);
					if (const auto* childHierarchy = registry.try_get<HierarchyComponent>(child))
						child = childHierarchy->nextSibling;
					else
						break;
				}
			}
		}
	}

	void ExtractEditorSceneSnapshot(const Scene& scene, EditorSceneSnapshot& out, const entt::entity selectedEntity)
	{
		out.Clear();
		const auto&		 registry = scene.GetRegistry();
		ResourceManager* rm = scene.GetResourceManager();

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

		if (scene.HasCamera())
		{
			out.activeCameraEntity = scene.GetCameraEntity();
			if (const auto* cam = registry.try_get<CameraComponent>(out.activeCameraEntity))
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
				snap.rotation = transform->rotation;
				snap.scale = transform->scale;
				snap.worldMatrix = transform->worldMatrix;

				if (snap.parent != entt::null && registry.valid(snap.parent))
				{
					if (const auto* parentTransform = registry.try_get<TransformComponent>(snap.parent))
						snap.parentWorldMatrix = parentTransform->worldMatrix;
				}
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

			if (const auto* spotLight = registry.try_get<SpotLightComponent>(entity))
			{
				snap.hasSpotLight = true;
				snap.spotLightColor = spotLight->color;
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
			snap.hasModel = registry.try_get<ModelComponent>(entity) != nullptr;
			snap.hasTerrainChunk = registry.try_get<TerrainChunkComponent>(entity) != nullptr;
			snap.hasGrassChunk = registry.try_get<GrassChunkComponent>(entity) != nullptr;
			snap.hasWaterChunk = registry.try_get<WaterChunkComponent>(entity) != nullptr;

			const size_t idx = out.entities.size();
			out.entityIndex[entity] = idx;
			if (snap.parent == entt::null)
				out.rootEntities.push_back(entity);
			if (snap.hasTransform && entity != out.activeCameraEntity &&
				(snap.hasPointLight || snap.hasSpotLight || snap.hasDirectionalLight || snap.hasCamera))
			{
				out.billboardEntityIndices.push_back(idx);
			}
			out.entities.push_back(std::move(snap));
		}

		// Compute local AABB bounds ONLY for the currently selected entity.
		if (rm && selectedEntity != entt::null && registry.valid(selectedEntity))
		{
			if (EditorEntitySnapshot* selSnap = out.FindMutable(selectedEntity))
			{
				if (selSnap->hasMesh)
				{
					if (const MeshResourceCache* meshData = rm->GetMeshData(selSnap->meshId))
					{
						selSnap->hasBounds = true;
						selSnap->boundsMin = meshData->boundsMin;
						selSnap->boundsMax = meshData->boundsMax;
					}
				}
				else if (selSnap->hasTransform && !selSnap->children.empty())
				{
					if (const auto* rootTransform = registry.try_get<TransformComponent>(selectedEntity))
					{
						bool	hasAgg = false;
						Vector3 aggMin(std::numeric_limits<float>::max());
						Vector3 aggMax(std::numeric_limits<float>::lowest());
						ComputeAggregateBoundsForEntity(
							registry, rm, selectedEntity, selectedEntity, rootTransform->inverseWorldMatrix, hasAgg, aggMin, aggMax);
						if (hasAgg)
						{
							selSnap->hasBounds = true;
							selSnap->boundsMin = aggMin;
							selSnap->boundsMax = aggMax;
						}
					}
				}
			}
		}
	}
}

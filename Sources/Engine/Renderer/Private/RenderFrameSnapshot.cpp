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

#include "Renderer/RenderFrameSnapshot.hpp"

#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>

#include <cmath>

namespace BetterThanNothing
{
	void ExtractRenderFrameSnapshot(
		const Scene&			  scene,
		const RenderSettingsData& settings,
		const float				  deltaTime,
		const uint64_t			  frameNumber,
		RenderFrameSnapshot&	  out,
		const float				  interpolationAlpha,
		const float				  fixedDeltaTime,
		const uint32_t			  simulationSteps,
		const uint64_t			  totalSimulationSteps)
	{
		out.Clear();
		out.frameNumber = frameNumber;
		out.deltaTime = deltaTime;
		out.fixedDeltaTime = fixedDeltaTime;
		out.interpolationAlpha = std::clamp(interpolationAlpha, 0.0f, 1.0f);
		out.simulationSteps = simulationSteps;
		out.totalSimulationSteps = totalSimulationSteps;
		out.simulationPaused = settings.editorSimulationPaused;
		out.settings = settings;

		const auto& registry = scene.GetRegistry();

		if (scene.HasCamera())
		{
			const entt::entity camEntity = scene.GetCameraEntity();
			if (const auto* cam = registry.try_get<CameraComponent>(camEntity))
			{
				out.camera.valid = true;
				out.camera.fov = cam->fov;
				out.camera.nearPlane = cam->nearPlane;
				out.camera.farPlane = cam->farPlane;
				out.camera.exposure = cam->GetExposure();
				out.camera.viewMatrix = cam->viewMatrix;
				out.camera.worldPosition = cam->worldPosition;
				out.camera.worldRotation = cam->worldRotation;
				out.camera.prevViewMatrix = cam->hasPrevState ? cam->prevViewMatrix : cam->viewMatrix;
				out.camera.prevWorldPosition = cam->hasPrevState ? cam->prevWorldPosition : cam->worldPosition;
				out.camera.prevWorldRotation = cam->hasPrevState ? cam->prevWorldRotation : cam->worldRotation;
			}
		}

		if (const auto dirLightView = scene.GetView<DirectionalLightComponent>(); dirLightView.begin() != dirLightView.end())
		{
			const auto& dirLight = dirLightView.get<DirectionalLightComponent>(*dirLightView.begin());
			out.directionalLight.direction = dirLight.direction;
			out.directionalLight.prevDirection = dirLight.hasPrevState ? dirLight.prevDirection : dirLight.direction;
			out.directionalLight.color = dirLight.color;
			out.directionalLight.illuminanceLux = dirLight.illuminanceLux;
		}

		const auto pointLightView = scene.GetView<TransformComponent, PointLightComponent>();
		out.pointLights.reserve(pointLightView.size_hint());
		for (auto [entity, transform, light] : pointLightView.each())
		{
			PointLightSnapshot snap{};
			snap.entityId = static_cast<uint32_t>(entity);
			snap.position = transform.GetWorldPosition();
			snap.prevPosition = transform.hasPrevWorldMatrix ? transform.prevWorldMatrix.GetTranslation() : snap.position;
			snap.color = light.color;
			snap.luminousPowerLm = light.luminousPowerLm;
			snap.radius = light.radius;
			out.pointLights.push_back(snap);
		}

		const auto spotLightView = scene.GetView<TransformComponent, SpotLightComponent>();
		out.spotLights.reserve(spotLightView.size_hint());
		for (auto [entity, transform, light] : spotLightView.each())
		{
			const glm::mat4& worldMat = transform.worldMatrix.Value();
			const glm::vec3	 dirGlm = glm::vec3(worldMat * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
			const float		 dirLen = glm::length(dirGlm);

			const glm::mat4& prevWorldMat = transform.hasPrevWorldMatrix ? transform.prevWorldMatrix.Value() : worldMat;
			const glm::vec3	 prevDirGlm = glm::vec3(prevWorldMat * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
			const float		 prevDirLen = glm::length(prevDirGlm);

			SpotLightSnapshot snap{};
			snap.entityId = static_cast<uint32_t>(entity);
			snap.position = transform.GetWorldPosition();
			snap.prevPosition = transform.hasPrevWorldMatrix ? transform.prevWorldMatrix.GetTranslation() : snap.position;
			snap.direction = dirLen > 1e-6f ? Vector3(dirGlm / dirLen) : Vector3(0.0f, -1.0f, 0.0f);
			snap.prevDirection = prevDirLen > 1e-6f ? Vector3(prevDirGlm / prevDirLen) : snap.direction;
			snap.color = light.color;
			snap.luminousPowerLm = light.luminousPowerLm;
			snap.radius = light.radius;
			snap.cosInnerCone = std::cos(light.innerConeAngle);
			snap.cosOuterCone = std::cos(light.outerConeAngle);
			out.spotLights.push_back(snap);
		}

		if (const auto waterSystemView = scene.GetView<WaterSystemComponent>(); waterSystemView.begin() != waterSystemView.end())
		{
			out.waterSystem = waterSystemView.get<WaterSystemComponent>(*waterSystemView.begin());
		}

		if (const auto windView = scene.GetView<WindComponent>(); windView.begin() != windView.end())
		{
			out.wind = WindSystem::ExtractSnapshot(windView.get<WindComponent>(*windView.begin()));
		}

		const auto grassColliderView = scene.GetView<TransformComponent, GrassColliderComponent>();
		out.grassColliders.reserve(grassColliderView.size_hint());
		for (auto [entity, transform, collider] : grassColliderView.each())
		{
			if (collider.radius <= 0.0f)
				continue;
			const Vector3 worldCenter = transform.worldMatrix.TransformPoint(collider.offset);
			const float	  maxScale = std::max({std::abs(transform.scale.GetX()), std::abs(transform.scale.GetY()), std::abs(transform.scale.GetZ())});
			out.grassColliders.emplace_back(worldCenter.GetX(), worldCenter.GetY(), worldCenter.GetZ(), collider.radius * maxScale);
		}

		const auto meshView = scene.GetView<TransformComponent, MeshComponent>();
		out.renderables.reserve(meshView.size_hint());
		for (auto [entity, transform, meshComp] : meshView.each())
		{
			if (meshComp.meshId == InvalidResourceId)
				continue;

			RenderableFlags flags = RenderableFlags::None;
			if (registry.all_of<GrassChunkComponent>(entity))
				flags |= RenderableFlags::GrassChunk;
			if (registry.all_of<WaterChunkComponent>(entity))
				flags |= RenderableFlags::WaterChunk;
			if (registry.all_of<TerrainChunkComponent>(entity))
				flags |= RenderableFlags::TerrainChunk;

			RenderableSnapshot item{};
			item.entityId = static_cast<uint32_t>(entity);
			item.teleportGeneration = transform.teleportGeneration;
			item.meshId = meshComp.meshId;
			item.materialId = meshComp.materialId;
			item.textureId = meshComp.textureId;
			item.worldMatrix = transform.worldMatrix;
			item.prevWorldMatrix = transform.hasPrevWorldMatrix ? transform.prevWorldMatrix : transform.worldMatrix;
			item.flags = flags;
			out.renderables.push_back(item);
		}
	}
}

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

#include <Scene/SceneStateBackup.hpp>

#include <Scene/Scene.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/TransformSystem.hpp>

namespace BetterThanNothing
{
	void SceneStateBackup::Clear() noexcept
	{
		m_capturedEntities.clear();
		m_entities.clear();
		m_hasBackup = false;
	}

	void SceneStateBackup::Capture(const Scene& scene)
	{
		Clear();
		const auto& registry = scene.GetRegistry();

		const auto* entityStorage = registry.storage<entt::entity>();
		if (!entityStorage)
		{
			m_hasBackup = true;
			return;
		}
		m_entities.reserve(entityStorage->size());
		m_capturedEntities.reserve(entityStorage->size());

		for (const entt::entity entity : *entityStorage)
		{
			if (!registry.valid(entity))
				continue;

			m_capturedEntities.insert(entity);

			EntityBackup backup{};
			backup.entity = entity;

			if (const auto* name = registry.try_get<NameComponent>(entity))
			{
				backup.hasName = true;
				backup.name = *name;
			}

			if (const auto* hierarchy = registry.try_get<HierarchyComponent>(entity))
			{
				backup.hasHierarchy = true;
				backup.hierarchy = *hierarchy;
			}

			if (const auto* transform = registry.try_get<TransformComponent>(entity))
			{
				backup.hasTransform = true;
				backup.position = transform->position;
				backup.rotation = transform->rotation;
				backup.scale = transform->scale;
			}

			if (const auto* cam = registry.try_get<CameraComponent>(entity))
			{
				backup.hasCamera = true;
				backup.fov = cam->fov;
				backup.nearPlane = cam->nearPlane;
				backup.farPlane = cam->farPlane;
				backup.aperture = cam->aperture;
				backup.shutterSpeed = cam->shutterSpeed;
				backup.iso = cam->iso;
				backup.evCompensation = cam->evCompensation;
			}

			if (const auto* controller = registry.try_get<CameraControllerComponent>(entity))
			{
				backup.hasCameraController = true;
				backup.moveSpeed = controller->moveSpeed;
				backup.rotateSpeed = controller->rotateSpeed;
				backup.yaw = controller->yaw;
				backup.pitch = controller->pitch;
			}

			if (const auto* dirLight = registry.try_get<DirectionalLightComponent>(entity))
			{
				backup.hasDirectionalLight = true;
				backup.dirLightDirection = dirLight->direction;
				backup.dirLightColor = dirLight->color;
				backup.dirLightIlluminanceLux = dirLight->illuminanceLux;
			}

			if (const auto* pointLight = registry.try_get<PointLightComponent>(entity))
			{
				backup.hasPointLight = true;
				backup.pointLightColor = pointLight->color;
				backup.pointLightPowerLm = pointLight->luminousPowerLm;
				backup.pointLightRadius = pointLight->radius;
			}

			if (const auto* spotLight = registry.try_get<SpotLightComponent>(entity))
			{
				backup.hasSpotLight = true;
				backup.spotLightColor = spotLight->color;
				backup.spotLightPowerLm = spotLight->luminousPowerLm;
				backup.spotLightRadius = spotLight->radius;
				backup.spotLightInnerConeAngle = spotLight->innerConeAngle;
				backup.spotLightOuterConeAngle = spotLight->outerConeAngle;
			}

			if (const auto* wind = registry.try_get<WindComponent>(entity))
			{
				backup.hasWind = true;
				backup.wind = *wind;
			}

			m_entities.push_back(std::move(backup));
		}

		m_hasBackup = true;
	}

	void SceneStateBackup::Restore(Scene& scene) const
	{
		if (!m_hasBackup)
			return;

		entt::registry& registry = scene.GetRegistry();

		// Destroy any entities spawned during Play mode.
		std::vector<entt::entity> toDestroy;
		for (const entt::entity entity : registry.storage<entt::entity>())
		{
			if (registry.valid(entity) && !m_capturedEntities.contains(entity))
				toDestroy.push_back(entity);
		}
		for (const entt::entity entity : toDestroy)
		{
			if (registry.valid(entity))
				scene.DestroyEntity(entity);
		}

		// Restore captured mutable components for still-valid entities.
		for (const EntityBackup& backup : m_entities)
		{
			const entt::entity entity = backup.entity;
			if (!registry.valid(entity))
				continue;

			if (backup.hasName)
			{
				auto& name = registry.get_or_emplace<NameComponent>(entity);
				name = backup.name;
			}

			if (backup.hasHierarchy)
			{
				auto& hierarchy = registry.get_or_emplace<HierarchyComponent>(entity);
				hierarchy = backup.hierarchy;
			}

			if (backup.hasTransform)
			{
				auto& transform = registry.get_or_emplace<TransformComponent>(entity);
				transform.position = backup.position;
				transform.rotation = backup.rotation;
				transform.scale = backup.scale;
				transform.dirty = true;
				transform.ResetInterpolationHistory();
			}

			if (backup.hasCamera)
			{
				auto& cam = registry.get_or_emplace<CameraComponent>(entity);
				cam.fov = backup.fov;
				cam.nearPlane = backup.nearPlane;
				cam.farPlane = backup.farPlane;
				cam.aperture = backup.aperture;
				cam.shutterSpeed = backup.shutterSpeed;
				cam.iso = backup.iso;
				cam.evCompensation = backup.evCompensation;
				cam.ResetInterpolationHistory();
			}

			if (backup.hasCameraController)
			{
				auto& controller = registry.get_or_emplace<CameraControllerComponent>(entity);
				controller.moveSpeed = backup.moveSpeed;
				controller.rotateSpeed = backup.rotateSpeed;
				controller.yaw = backup.yaw;
				controller.pitch = backup.pitch;
			}

			if (backup.hasDirectionalLight)
			{
				auto& dirLight = registry.get_or_emplace<DirectionalLightComponent>(entity);
				dirLight.direction = backup.dirLightDirection;
				dirLight.color = backup.dirLightColor;
				dirLight.illuminanceLux = backup.dirLightIlluminanceLux;
				dirLight.ResetInterpolationHistory();
			}

			if (backup.hasPointLight)
			{
				auto& pointLight = registry.get_or_emplace<PointLightComponent>(entity);
				pointLight.color = backup.pointLightColor;
				pointLight.luminousPowerLm = backup.pointLightPowerLm;
				pointLight.radius = backup.pointLightRadius;
			}

			if (backup.hasSpotLight)
			{
				auto& spotLight = registry.get_or_emplace<SpotLightComponent>(entity);
				spotLight.color = backup.spotLightColor;
				spotLight.luminousPowerLm = backup.spotLightPowerLm;
				spotLight.radius = backup.spotLightRadius;
				spotLight.innerConeAngle = backup.spotLightInnerConeAngle;
				spotLight.outerConeAngle = backup.spotLightOuterConeAngle;
			}

			if (backup.hasWind)
			{
				auto& wind = registry.get_or_emplace<WindComponent>(entity);
				wind = backup.wind;
				wind.ResetInterpolationHistory();
			}
		}

		// Rebuild world matrices and camera views, then reset interpolation
		// histories again so prev == current (no 1-frame interpolation jump).
		TransformSystem::UpdateTransforms(registry);
		CameraSystem::UpdateCameras(registry);

		for (const entt::entity entity : registry.view<TransformComponent>())
			registry.get<TransformComponent>(entity).ResetInterpolationHistory();
		for (const entt::entity entity : registry.view<CameraComponent>())
			registry.get<CameraComponent>(entity).ResetInterpolationHistory();
		for (const entt::entity entity : registry.view<DirectionalLightComponent>())
			registry.get<DirectionalLightComponent>(entity).ResetInterpolationHistory();
		for (const entt::entity entity : registry.view<WindComponent>())
			registry.get<WindComponent>(entity).ResetInterpolationHistory();
	}
}

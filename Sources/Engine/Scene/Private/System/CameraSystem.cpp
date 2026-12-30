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

#include "Scene/System/CameraSystem.hpp"

#include "Scene/Scene.hpp"
#include "Scene/SceneObject_Components.hpp"

#include <Math/Matrix4.hpp>

namespace BetterThanNothing
{
	void CameraSystem::Update(Scene& scene, const float deltaTime)
	{
		(void)deltaTime;
		UpdateCameras(scene.GetRegistry());
	}

	void CameraSystem::UpdateCameras(entt::registry& registry)
	{
		const auto view = registry.view<CameraComponent, TransformComponent>();
		for (const entt::entity entity : view)
			UpdateCamera(registry, entity);
	}

	void CameraSystem::UpdateCamera(entt::registry& registry, const entt::entity entity)
	{
		auto* camera = registry.try_get<CameraComponent>(entity);
		auto* transform = registry.try_get<TransformComponent>(entity);
		if (!camera || !transform)
			return;

		if (camera->hasPrevState)
		{
			camera->prevViewMatrix = camera->viewMatrix;
			camera->prevWorldPosition = camera->worldPosition;
			camera->prevWorldRotation = camera->worldRotation;
		}

		// View matrix from the camera's world transform. It is built from the
		// local position/rotation directly (scale is ignored, like the legacy
		// Camera class did) so a root camera reproduces the exact legacy formula
		// rotate(orientation.Conjugated()) * translate(-position).
		Matrix4	   view = Matrix4(transform->rotation.Conjugated()) * Matrix4::Identity.Translate(-transform->position);
		Quaternion worldRotation = transform->rotation.Normalized();

		const auto* hierarchy = registry.try_get<HierarchyComponent>(entity);
		if (hierarchy && hierarchy->parent != entt::null && registry.valid(hierarchy->parent))
		{
			// world = parentWorld * local  =>  world^-1 = local^-1 * parentWorld^-1
			// TransformSystem runs first and already maintains the inverse matrix.
			if (const auto* parentTransform = registry.try_get<TransformComponent>(hierarchy->parent))
			{
				view = view * parentTransform->inverseWorldMatrix;
				Vector3	   unusedPos{};
				Quaternion decomposedRot{};
				Vector3	   unusedScale{};
				if (view.Inverted().Decompose(unusedPos, decomposedRot, unusedScale))
					worldRotation = decomposedRot.Normalized();
			}
		}

		camera->viewMatrix = view;
		camera->worldPosition = transform->worldMatrix.GetTranslation();
		camera->worldRotation = worldRotation;

		if (!camera->hasPrevState)
		{
			camera->prevViewMatrix = camera->viewMatrix;
			camera->prevWorldPosition = camera->worldPosition;
			camera->prevWorldRotation = camera->worldRotation;
			camera->hasPrevState = true;
		}
	}
}

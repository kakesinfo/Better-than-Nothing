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

#include "Core/System/CameraControllerSystem.hpp"

#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <Common/RenderSettings.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>
#include <Platform/LegacyInputManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>

namespace BetterThanNothing
{
	void CameraControllerSystem::Update(Scene& scene, const float deltaTime)
	{
		entt::registry& registry = scene.GetRegistry();
		const auto		view = registry.view<CameraComponent, CameraControllerComponent, TransformComponent>();

		// Issue #60 C5: when the editor viewport path is active, only respond
		// to input when the Viewport window is hovered/focused. This prevents
		// the camera from moving while the user interacts with docked panels.
		// In release builds (no editor), editorViewportActive is always false
		// and camera input works as before.
		const auto& settings = RenderSettings::Get();
		const bool	inputGateClosed = settings.editorViewportActive && !settings.editorViewportHovered && !settings.editorViewportFocused;

		for (const entt::entity entity : view)
		{
			auto& controller = view.get<CameraControllerComponent>(entity);
			auto& transform = view.get<TransformComponent>(entity);

			if (!inputGateClosed && !settings.editorViewportGizmoActive && LegacyInputManager::IsMouseButtonPressed(EMouseButton::Left))
			{
				const Vector2 delta = LegacyInputManager::GetMouseDelta();
				if (delta.GetX() != 0.0f || delta.GetY() != 0.0f)
				{
					controller.SetYawPitch(
						transform, controller.yaw - delta.GetX() * controller.rotateSpeed, controller.pitch - delta.GetY() * controller.rotateSpeed
					);
				}
			}

			const float		 moveSpeed = controller.moveSpeed * deltaTime;
			const Quaternion rotation = controller.ComputeRotation();
			auto			 deltaPos = Vector3::Zero;

			if (!inputGateClosed)
			{
				if (LegacyInputManager::IsKeyPressed(EKey::W))
					deltaPos += rotation * Vector3::Forward * moveSpeed;
				if (LegacyInputManager::IsKeyPressed(EKey::S))
					deltaPos -= rotation * Vector3::Forward * moveSpeed;
				if (LegacyInputManager::IsKeyPressed(EKey::D))
					deltaPos += rotation * Vector3::Right * moveSpeed;
				if (LegacyInputManager::IsKeyPressed(EKey::A))
					deltaPos -= rotation * Vector3::Right * moveSpeed;
				if (LegacyInputManager::IsKeyPressed(EKey::Space))
					deltaPos += Vector3::Up * moveSpeed;
				if (LegacyInputManager::IsKeyPressed(EKey::LeftShift))
					deltaPos -= Vector3::Up * moveSpeed;
			}

			if (deltaPos != Vector3::Zero)
				transform.Translate(deltaPos);
		}
	}
}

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

#pragma once

#include <Data/Graphics/DirectionalLightData.hpp>
#include <Data/Graphics/LightData.hpp>
#include <entt/entt.hpp>
#include <memory>
#include <string>
#include <string_view>

namespace BetterThanNothing
{
	class ResourceManager;
	class SceneObject;

	class Scene
	{
	public:
		explicit Scene(ResourceManager* resourceManager);
		~Scene();

		Scene(const Scene&) = delete;
		Scene& operator=(const Scene&) = delete;
		Scene(Scene&&) = delete;
		Scene& operator=(Scene&&) = delete;

		static std::unique_ptr<Scene> Create(ResourceManager* resourceManager);

		// Creates the camera as a regular entity (TransformComponent +
		// CameraComponent) and returns it. Any previous camera entity is destroyed.
		SceneObject InitCamera(float fov, float nearPlane, float farPlane);
		// Lookup helper for the primary camera entity; invalid if none exists.
		[[nodiscard]] SceneObject  GetCamera();
		[[nodiscard]] entt::entity GetCameraEntity() const noexcept { return m_cameraEntity; }
		[[nodiscard]] bool		   HasCamera() const;

		SceneObject CreateObject(std::string_view name = "");
		SceneObject GetObject(entt::entity entity);
		void		DestroyObject(const SceneObject& object);
		void		DestroyEntity(entt::entity entity);

		void			   SetParent(entt::entity child, entt::entity parent);
		void			   RemoveParent(entt::entity child);
		[[nodiscard]] bool IsDescendantOf(entt::entity entity, entt::entity potentialAncestor) const;

		SceneObject LoadModel(const std::string& path, bool preTransform = false, float lightIntensityScale = 1.0f);

		SceneObject SetDirectionalLight(const DirectionalLightData& data, std::string_view name = "Directional Light");
		SceneObject AddPointLight(const LightData& data, std::string_view name = "Point Light");

		[[nodiscard]] entt::registry&		GetRegistry() { return m_registry; }
		[[nodiscard]] const entt::registry& GetRegistry() const { return m_registry; }
		[[nodiscard]] ResourceManager*		GetResourceManager() const noexcept { return m_resourceManager; }

		template <typename... Components>
		[[nodiscard]] auto GetView()
		{
			return m_registry.view<Components...>();
		}

		template <typename... Components>
		[[nodiscard]] auto GetView() const
		{
			return m_registry.view<Components...>();
		}

	private:
		void DetachFromParent(entt::entity child);

		ResourceManager*	 m_resourceManager = nullptr;
		entt::registry		 m_registry;
		entt::entity		 m_cameraEntity = entt::null;
		uint32_t			 m_pointLightCounter = 0;
	};
}

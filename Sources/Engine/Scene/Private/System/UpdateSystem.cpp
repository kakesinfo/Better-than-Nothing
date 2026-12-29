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

#include "Scene/System/UpdateSystem.hpp"

#include "Scene/Scene.hpp"
#include "Scene/SceneObject.hpp"
#include "Scene/SceneObject_Components.hpp"

namespace BetterThanNothing
{
	void UpdateSystem::Update(Scene& scene, const float deltaTime)
	{
		entt::registry& registry = scene.GetRegistry();

		// Snapshot update entities so callbacks may safely spawn/destroy entities
		m_updateEntitiesScratch.clear();
		const auto updateView = registry.view<UpdateComponent>();
		m_updateEntitiesScratch.reserve(updateView.size());
		for (const entt::entity entity : updateView)
			m_updateEntitiesScratch.push_back(entity);

		for (const entt::entity entity : m_updateEntitiesScratch)
		{
			if (!registry.valid(entity))
				continue;

			auto* update = registry.try_get<UpdateComponent>(entity);
			if (update && update->onUpdate)
			{
				// Keep the callable alive even if the callback destroys its own
				// entity or removes its UpdateComponent during execution.
				auto		onUpdate = update->onUpdate;
				SceneObject obj = scene.GetObject(entity);
				onUpdate(obj, deltaTime);
			}
		}
	}
}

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

#include "ISystem.hpp"

#include <cstddef>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace BetterThanNothing
{
	class Scene;

	// Owns the ordered list of systems the Engine runs each frame.
	// Systems execute in registration order; disabled systems are skipped.
	class SystemManager
	{
	public:
		template <typename T, typename... Args>
		T& AddSystem(Args&&... args)
		{
			static_assert(std::is_base_of_v<ISystem, T>, "AddSystem requires an ISystem subclass");
			auto system = std::make_unique<T>(std::forward<Args>(args)...);
			T&	 result = *system;
			m_systems.push_back(std::move(system));
			return result;
		}

		void Update(Scene& scene, const float deltaTime)
		{
			for (const auto& system : m_systems)
			{
				if (system->IsEnabled())
					system->Update(scene, deltaTime);
			}
		}

		bool SetEnabled(const std::string_view name, const bool enabled)
		{
			for (const auto& system : m_systems)
			{
				if (system->GetName() == name)
				{
					system->SetEnabled(enabled);
					return true;
				}
			}
			return false;
		}

		template <typename T>
		[[nodiscard]] T* GetSystem()
		{
			for (const auto& system : m_systems)
			{
				if (auto* casted = dynamic_cast<T*>(system.get()))
					return casted;
			}
			return nullptr;
		}

		[[nodiscard]] std::size_t GetSystemCount() const { return m_systems.size(); }

	private:
		std::vector<std::unique_ptr<ISystem>> m_systems;
	};
}

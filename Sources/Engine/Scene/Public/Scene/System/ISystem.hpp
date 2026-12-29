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

#include <string_view>

namespace BetterThanNothing
{
	class Scene;

	// Base interface for per-frame ECS systems. Systems hold behavior that
	// operates on the Scene's registry; the Scene itself only owns data.
	// Systems are scheduled in registration order by the SystemManager.
	class ISystem
	{
	public:
		virtual ~ISystem() = default;

		virtual void						   Update(Scene& scene, float deltaTime) = 0;
		[[nodiscard]] virtual std::string_view GetName() const = 0;

		void			   SetEnabled(const bool enabled) { m_enabled = enabled; }
		[[nodiscard]] bool IsEnabled() const { return m_enabled; }

	private:
		bool m_enabled = true;
	};
}

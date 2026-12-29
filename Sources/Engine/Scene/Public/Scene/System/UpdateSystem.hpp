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

#include <entt/entt.hpp>
#include <vector>

namespace BetterThanNothing
{
	// Runs the per-entity UpdateComponent callbacks. The target entity list is
	// snapshotted into a scratch buffer before invoking any callback so that
	// callbacks can safely spawn or destroy entities during the iteration.
	class UpdateSystem final : public ISystem
	{
	public:
		void						   Update(Scene& scene, float deltaTime) override;
		[[nodiscard]] std::string_view GetName() const override { return "UpdateSystem"; }

	private:
		std::vector<entt::entity> m_updateEntitiesScratch;
	};
}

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

#pragma once

#include <Data/Graphics/PointLightData.hpp>
#include <Math/Vector3.hpp>

#include <algorithm>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace BetterThanNothing
{
	// Selects the indices of the maxLights lights nearest to the camera.
	// Hysteresis: lights whose entity id is in prevSelectedEntities get their
	// distance sort key scaled by hysteresisKeep (< 1), so a light hovering around
	// the selection boundary stays selected instead of popping in and out between
	// frames. prevSelectedEntities is updated to the new selection.
	// Precondition: lights.size() > maxLights and entityIds.size() == lights.size().
	inline std::vector<uint32_t> SelectNearestLightIndices(
		const std::vector<PointLightData>& lights,
		const std::vector<uint32_t>&		 entityIds,
		const Vector3&						 cameraPosition,
		const uint32_t						 maxLights,
		const float							 hysteresisKeep,
		std::unordered_set<uint32_t>&		 prevSelectedEntities)
	{
		std::vector<uint32_t> indices(lights.size());
		for (uint32_t i = 0; i < static_cast<uint32_t>(indices.size()); ++i)
			indices[i] = i;

		const auto sortKey = [&](const uint32_t index) {
			float key = Vector3::Distance2(lights[index].position, cameraPosition);
			if (prevSelectedEntities.contains(entityIds[index]))
				key *= hysteresisKeep;
			return key;
		};
		std::ranges::nth_element(indices, indices.begin() + maxLights, [&](const uint32_t a, const uint32_t b) {
			return sortKey(a) < sortKey(b);
		});
		indices.resize(maxLights);

		prevSelectedEntities.clear();
		for (const uint32_t index : indices)
			prevSelectedEntities.insert(entityIds[index]);

		return indices;
	}
}

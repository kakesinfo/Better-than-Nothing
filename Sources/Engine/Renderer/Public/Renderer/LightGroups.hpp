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
#include <cfloat>
#include <cstdint>
#include <vector>

namespace BetterThanNothing
{
	// Builds a gridDim^3 spatial grid over the given lights (2-level light
	// hierarchy v1). Lights are counting-sorted by cell so each group owns a
	// contiguous range [startIndex, startIndex + count) of outReorderedIndices;
	// group AABBs bound their lights' spheres (position +/- radius). Empty
	// groups get an inverted AABB that never intersects anything.
	// Out vectors are resized by the call and reused across frames by the caller.
	inline void BuildLightGroups(
		const std::vector<PointLightData>& lights,
		const uint32_t					 gridDim,
		std::vector<LightGroupData>&		 outGroups,
		std::vector<uint32_t>&			 outReorderedIndices)
	{
		const uint32_t groupCount = gridDim * gridDim * gridDim;
		outGroups.resize(groupCount);
		outReorderedIndices.resize(lights.size());

		for (auto& group : outGroups)
		{
			group.bmin = Vector3(FLT_MAX, FLT_MAX, FLT_MAX);
			group.bmax = Vector3(-FLT_MAX, -FLT_MAX, -FLT_MAX);
			group.startIndex = 0u;
			group.count = 0u;
		}
		if (lights.empty() || gridDim == 0u)
			return;

		// Bounding box of the light positions.
		Vector3 boxMin = lights[0].position;
		Vector3 boxMax = lights[0].position;
		for (const auto& light : lights)
		{
			boxMin = Vector3::Min(boxMin, light.position);
			boxMax = Vector3::Max(boxMax, light.position);
		}

		// Per-axis cell size; degenerate axes (all lights on one plane) get a unit
		// size so every light lands in cell 0 of that axis.
		const Vector3 extent = boxMax - boxMin;
		const auto	  cellSize = [&](const float e) { return e > 1e-6f ? e / static_cast<float>(gridDim) : 1.0f; };
		const float	  cellX = cellSize(extent.GetX());
		const float	  cellY = cellSize(extent.GetY());
		const float	  cellZ = cellSize(extent.GetZ());

		const auto cellCoord = [&](const float v, const float min, const float size) {
			const int c = static_cast<int>((v - min) / size);
			return static_cast<uint32_t>(std::clamp(c, 0, static_cast<int>(gridDim) - 1));
		};

		// Assign lights to cells and count per group.
		std::vector<uint32_t> counts(groupCount, 0u);
		std::vector<uint32_t> cellOf(lights.size());
		for (uint32_t i = 0; i < static_cast<uint32_t>(lights.size()); ++i)
		{
			const Vector3& p = lights[i].position;
			const uint32_t x = cellCoord(p.GetX(), boxMin.GetX(), cellX);
			const uint32_t y = cellCoord(p.GetY(), boxMin.GetY(), cellY);
			const uint32_t z = cellCoord(p.GetZ(), boxMin.GetZ(), cellZ);
			const uint32_t g = x + gridDim * y + gridDim * gridDim * z;
			cellOf[i] = g;
			++counts[g];
		}

		// Prefix sums -> group start indices, then counting sort.
		std::vector<uint32_t> cursors(groupCount, 0u);
		uint32_t			  running = 0u;
		for (uint32_t g = 0; g < groupCount; ++g)
		{
			outGroups[g].startIndex = running;
			outGroups[g].count = counts[g];
			cursors[g] = running;
			running += counts[g];
		}
		for (uint32_t i = 0; i < static_cast<uint32_t>(lights.size()); ++i)
			outReorderedIndices[cursors[cellOf[i]]++] = i;

		// Group AABBs bound their lights' spheres.
		for (uint32_t i = 0; i < static_cast<uint32_t>(lights.size()); ++i)
		{
			const PointLightData& light = lights[i];
			LightGroupData&		 group = outGroups[cellOf[i]];
			const Vector3		 lo(light.position.GetX() - light.radius, light.position.GetY() - light.radius, light.position.GetZ() - light.radius);
			const Vector3		 hi(light.position.GetX() + light.radius, light.position.GetY() + light.radius, light.position.GetZ() + light.radius);
			group.bmin = Vector3::Min(group.bmin, lo);
			group.bmax = Vector3::Max(group.bmax, hi);
		}
	}
}

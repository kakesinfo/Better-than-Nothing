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

#include "Math/Vector3.hpp"
#include <cstddef>

namespace BetterThanNothing
{
	struct PointLightData
	{
		alignas(16) Vector3 position;
		float radius = 25.0f;
		alignas(16) Vector3 color;
		float luminousPowerLm = 150000.0f;
	};

	static_assert(offsetof(PointLightData, position) == 0);
	static_assert(offsetof(PointLightData, radius) == 12);
	static_assert(offsetof(PointLightData, color) == 16);
	static_assert(offsetof(PointLightData, luminousPowerLm) == 28);
	static_assert(sizeof(PointLightData) == 32);

	// Spatial group of point lights (2-level light hierarchy v1): a world-space
	// AABB plus the contiguous range of lights it contains in the upload buffer.
	// Matches the NATURAL std430 layout of LightGroupData in light_cull.comp:
	// after a vec3 (12 bytes) the next member sits at its natural offset, so
	// startIndex lands at 28 (not 32) — same convention as PointLightData above.
	struct LightGroupData
	{
		alignas(16) Vector3 bmin;		// @0, ends at 12
		alignas(16) Vector3 bmax;		// @16 (align 16), ends at 28
		uint32_t	 startIndex = 0;	// @28
		uint32_t	 count = 0;			// @32
	};

	static_assert(offsetof(LightGroupData, bmin) == 0);
	static_assert(offsetof(LightGroupData, bmax) == 16);
	static_assert(offsetof(LightGroupData, startIndex) == 28);
	static_assert(offsetof(LightGroupData, count) == 32);
	static_assert(sizeof(LightGroupData) == 48);
}

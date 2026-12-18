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
	// Matches the std430 layout of LightGroupData in light_cull.comp.
	struct LightGroupData
	{
		alignas(16) Vector3 bmin;
		float		 _pad0 = 0.0f;
		alignas(16) Vector3 bmax;
		float		 _pad1 = 0.0f;
		uint32_t	 startIndex = 0;
		uint32_t	 count = 0;
		uint32_t	 _pad2 = 0;
		uint32_t	 _pad3 = 0;
	};

	static_assert(offsetof(LightGroupData, bmin) == 0);
	static_assert(offsetof(LightGroupData, bmax) == 16);
	static_assert(offsetof(LightGroupData, startIndex) == 32);
	static_assert(offsetof(LightGroupData, count) == 36);
	static_assert(sizeof(LightGroupData) == 48);
}

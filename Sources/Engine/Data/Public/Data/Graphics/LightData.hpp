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
#include <cstdint>

namespace BetterThanNothing
{
	// GPU-side punctual light type, stored in LightData::type.
	enum class ELightType : uint32_t
	{
		Point = 0,
		Spot = 1
	};

	// Unified punctual light (point + spot) uploaded to the GPU every frame.
	// Points use position/radius/color/luminousPowerLm; spots additionally use
	// direction (world-space emission axis, glTF node -Z) and the cone cosines.
	//
	// Layout matches the NATURAL std430 declaration of LightData in the shaders:
	// a member following a vec3 sits at its natural offset (e.g. radius @12 right
	// after position), NOT at the next 16-byte boundary. The static_asserts below
	// lock the C++ side to that layout — keep them in sync with the GLSL struct.
	struct LightData
	{
		alignas(16) Vector3 position;						// @0, ends at 12
		float		 radius = 25.0f;						// @12
		alignas(16) Vector3 color;							// @16, ends at 28
		float		 luminousPowerLm = 150000.0f;			// @28
		alignas(16) Vector3 direction = Vector3(0.0f, -1.0f, 0.0f); // @32, ends at 44 (spot emission axis)
		float		 cosInnerCone = 1.0f;					// @44 (cos of the inner cone angle)
		float		 cosOuterCone = 1.0f;					// @48 (cos of the outer cone angle)
		ELightType	 type = ELightType::Point;				// @52
	};

	static_assert(offsetof(LightData, position) == 0);
	static_assert(offsetof(LightData, radius) == 12);
	static_assert(offsetof(LightData, color) == 16);
	static_assert(offsetof(LightData, luminousPowerLm) == 28);
	static_assert(offsetof(LightData, direction) == 32);
	static_assert(offsetof(LightData, cosInnerCone) == 44);
	static_assert(offsetof(LightData, cosOuterCone) == 48);
	static_assert(offsetof(LightData, type) == 52);
	static_assert(sizeof(LightData) == 64);

	// Spatial group of point lights (2-level light hierarchy v1): a world-space
	// AABB plus the contiguous range of lights it contains in the upload buffer.
	// Matches the NATURAL std430 layout of LightGroupData in light_cull.comp:
	// after a vec3 (12 bytes) the next member sits at its natural offset, so
	// startIndex lands at 28 (not 32) — same convention as LightData above.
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

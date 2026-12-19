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

	// Binary BVH node over light spheres (MegaLights-style light hierarchy).
	// Internal nodes store child indices in leftOrStart/rightOrCount; leaves store
	// a contiguous range [leftOrStart, leftOrStart + rightOrCount) of the
	// BVH-reordered light buffer and set flags bit 0. bmin/bmax bound the union of
	// the subtree's light spheres and maxRadius is the largest light radius in the
	// subtree, which makes the per-pixel prune test conservative.
	// Natural std430 layout (matches the GLSL struct in the lighting shaders):
	// bmin @0, bmax @16, maxRadius @28, leftOrStart @32, rightOrCount @36,
	// flags @40, stride 48.
	struct LightBvhNode
	{
		alignas(16) Vector3 bmin;		// @0, ends at 12
		alignas(16) Vector3 bmax;		// @16, ends at 28
		float		 maxRadius = 0.0f;	// @28
		uint32_t	 leftOrStart = 0;	// @32 (internal: left child / leaf: first light)
		uint32_t	 rightOrCount = 0;	// @36 (internal: right child / leaf: light count)
		uint32_t	 flags = 0;			// @40 (bit 0: leaf)
		uint32_t	 _pad = 0;			// @44
	};

	static_assert(offsetof(LightBvhNode, bmin) == 0);
	static_assert(offsetof(LightBvhNode, bmax) == 16);
	static_assert(offsetof(LightBvhNode, maxRadius) == 28);
	static_assert(offsetof(LightBvhNode, leftOrStart) == 32);
	static_assert(offsetof(LightBvhNode, rightOrCount) == 36);
	static_assert(offsetof(LightBvhNode, flags) == 40);
	static_assert(sizeof(LightBvhNode) == 48);

	inline constexpr uint32_t LIGHT_BVH_LEAF_FLAG = 1u;
}

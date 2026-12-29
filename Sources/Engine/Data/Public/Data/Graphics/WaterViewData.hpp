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

#include "Math/Matrix4.hpp"
#include "Math/Vector4.hpp"
#include <cstddef>
#include <cstdint>

namespace BetterThanNothing
{
	inline constexpr uint32_t MAX_WATER_BODIES = 4u;

	struct WaterBodyGpu
	{
		// centerX, centerZ, inverse radiusX, inverse radiusZ
		alignas(16) Vector4 ellipse{0.0f, 0.0f, 1.0f, 1.0f};
		// waterLevel, depth fallback, blend margin, outer ellipse radius
		alignas(16) Vector4 params{0.0f, 4.0f, 0.0f, 1.0f};
	};

	// Small per-view clip plane and water-body state. Keeping this separate
	// from GlobalUniformData avoids changing the established 608-byte layout.
	// params.x = 0 disables clipping; any other value enables it and the plane
	// sign selects the retained half-space. camera = coverage, bodyIndex + 1,
	// static depth and wave-refined surface Y for the view camera.
	struct WaterClipData
	{
		alignas(16) Vector4 plane{0.0f, 1.0f, 0.0f, 0.0f};
		alignas(16) Vector4 params{0.0f, 0.0f, 0.0f, 0.0f};
		alignas(16) Vector4 camera{0.0f, 0.0f, 0.0f, 0.0f};
		uint32_t bodyCount = 0u;
		float submersionBlendWidth = 0.35f;
		float padding[2] = {0.0f, 0.0f};
		WaterBodyGpu bodies[MAX_WATER_BODIES]{};
	};

	// Per-frame data sampled by the water surface shader. The reflection matrix
	// includes the clip-X flip used to preserve winding in the mirrored pass.
	struct WaterViewData
	{
		alignas(16) Matrix4 reflectionViewProj = Matrix4::Identity;
		// x = planar reflection strength, y = refraction target strength,
		// z/w = shared half-res offscreen target dimensions in pixels.
		alignas(16) Vector4 params{0.0f, 0.0f, 1.0f, 1.0f};
	};

	static_assert(sizeof(WaterBodyGpu) == 32);
	static_assert(sizeof(WaterClipData) == 192);
	static_assert(offsetof(WaterClipData, plane) == 0);
	static_assert(offsetof(WaterClipData, params) == 16);
	static_assert(offsetof(WaterClipData, camera) == 32);
	static_assert(offsetof(WaterClipData, bodyCount) == 48);
	static_assert(offsetof(WaterClipData, submersionBlendWidth) == 52);
	static_assert(offsetof(WaterClipData, bodies) == 64);
	static_assert(sizeof(WaterViewData) == 80);
	static_assert(offsetof(WaterViewData, reflectionViewProj) == 0);
	static_assert(offsetof(WaterViewData, params) == 64);
}

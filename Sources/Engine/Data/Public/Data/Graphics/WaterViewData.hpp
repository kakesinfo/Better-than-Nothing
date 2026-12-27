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

namespace BetterThanNothing
{
	// Small per-view clip plane used by the offscreen water passes. Keeping this
	// separate from GlobalUniformData avoids changing the established 608-byte
	// layout shared by every shader. params.x = 0 disables clipping; any other
	// value enables it and the plane sign selects the retained half-space.
	struct WaterClipData
	{
		alignas(16) Vector4 plane{0.0f, 1.0f, 0.0f, 0.0f};
		alignas(16) Vector4 params{0.0f, 0.0f, 0.0f, 0.0f};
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

	static_assert(sizeof(WaterClipData) == 32);
	static_assert(offsetof(WaterClipData, plane) == 0);
	static_assert(offsetof(WaterClipData, params) == 16);
	static_assert(sizeof(WaterViewData) == 80);
	static_assert(offsetof(WaterViewData, reflectionViewProj) == 0);
	static_assert(offsetof(WaterViewData, params) == 64);
}

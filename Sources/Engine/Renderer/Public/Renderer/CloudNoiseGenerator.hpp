/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#pragma once

#include <cstdint>
#include <vector>

namespace BetterThanNothing
{
	class JobSystem;

	// Procedural tileable noise texture generation for volumetric clouds
	// (issue #51). Produces CPU-side pixel data uploaded to the GPU once at
	// startup — no per-frame cost.
	//
	// 3D noise layout (RGBA8, Nubis / Horizon Zero Dawn inspired):
	//   R = Perlin FBM          (low-frequency base cloud shape)
	//   G = Worley FBM low      (cellular billows, cells 4/8/16)
	//   B = Worley FBM high     (finer cellular detail, cells 8/16/32)
	//   A = Worley billow       (1 - F1, inverted cellular for edge erosion)
	//
	// 2D coverage map layout (RGBA8):
	//   R = coverage FBM        (tileable, sampled in world XZ)
	//   G = height gradient bias (cloud type: cumulus vs stratus)
	//   B = detail erosion bias
	//   A = unused (255)
	class CloudNoiseGenerator
	{
	public:
		static constexpr uint32_t kNoise3DSize = 32;
		static constexpr uint32_t kCoverageSize = 256;
		static constexpr uint32_t kDefaultNoise3DSeed = 0xC10D5EEDu;
		static constexpr uint32_t kDefaultCoverageSeed = 0xABCDEFu;

		// Generates a tileable 32³ RGBA8 Perlin-Worley noise volume.
		// Returns size³ * 4 bytes, row-major, slice-by-slice (Z outer, then Y, then X).
		[[nodiscard]] static std::vector<uint8_t> Generate3DNoise(
			uint32_t   size = kNoise3DSize,
			JobSystem* jobSystem = nullptr,
			uint32_t   seed = kDefaultNoise3DSeed);

		// Generates a tileable 256×256 RGBA8 cloud coverage / weather map.
		// Returns size * size * 4 bytes, row-major.
		[[nodiscard]] static std::vector<uint8_t> GenerateCoverageMap(
			uint32_t   size = kCoverageSize,
			JobSystem* jobSystem = nullptr,
			uint32_t   seed = kDefaultCoverageSeed);
	};
}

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
	// GPU-driven instanced & responsive grass constants (issue #57).
	// Combines Fan et al. (2015) patch instancing & tile management with
	// Jahrmann & Wimmer (2017) persistent Bézier physics and per-blade culling.
	inline constexpr uint32_t GRASS_PATCH_BLADE_COUNT = 32768u;
	inline constexpr uint32_t GRASS_TILE_GRID_DIM = 16u;
	inline constexpr uint32_t GRASS_TILE_COUNT = GRASS_TILE_GRID_DIM * GRASS_TILE_GRID_DIM; // 256 active toroidal tiles
	inline constexpr uint32_t GRASS_BLADES_PER_TILE = 16384u;
	inline constexpr uint32_t GRASS_TOTAL_SIM_BLADES = GRASS_TILE_COUNT * GRASS_BLADES_PER_TILE; // 4,194,304 candidate blades (64 blades/m^2)
	inline constexpr uint32_t GRASS_MAX_VISIBLE_BLADES = 1048576u;								 // 64 MB per-frame visible SSBO cap
	inline constexpr float	  GRASS_TILE_SIZE_M = 16.0f;										 // 16 * 16m = 256m x 256m around camera
	inline constexpr uint32_t MAX_GRASS_COLLIDERS = 64u;
	inline constexpr uint32_t GRASS_BLADE_INDEX_COUNT = 15u; // 7 vertices / 5 triangles with central spine (V-fold)

	namespace GrassGpuFlags
	{
		inline constexpr uint32_t EnableFrustumCull = 1u << 0;
		inline constexpr uint32_t EnableOrientationCull = 1u << 1;
		inline constexpr uint32_t EnableDistanceCull = 1u << 2;
		inline constexpr uint32_t EnableOcclusionCull = 1u << 3;
		inline constexpr uint32_t EnableSimulation = 1u << 4;
		inline constexpr uint32_t EnableCollisions = 1u << 5;
		inline constexpr uint32_t ResetAllTiles = 1u << 6;
	}

	// Pregenerated patch blade template (Fan et al. §3.1, Morton-sorted for B1 dithering).
	// std430-aligned: 32 bytes.
	struct GrassPatchBlade
	{
		alignas(16) Vector4 posAngleThreshold; // x = localX [0..1], y = localZ [0..1], z = angle [0..2pi], w = densityThreshold [0..1]
		alignas(16) Vector4 shapeColor;		   // x = height, y = width, z = stiffness [0.25..0.95], w = hueVar [0..1]
	};
	static_assert(offsetof(GrassPatchBlade, posAngleThreshold) == 0);
	static_assert(offsetof(GrassPatchBlade, shapeColor) == 16);
	static_assert(sizeof(GrassPatchBlade) == 32);

	// Persistent per-blade physical simulation state (Jahrmann & Wimmer §5).
	// std430-aligned: 32 bytes.
	struct GrassBladeSimState
	{
		alignas(16) Vector4 tipOffsetAndEta;		  // xyz = persistent (v2 - v0) offset, w = collision crippling eta [0..1]
		alignas(16) Vector4 prevTipOffsetAndTileHash; // xyz = previous frame (v2 - v0) offset for TAA, w = packed tile hash
	};
	static_assert(offsetof(GrassBladeSimState, tipOffsetAndEta) == 0);
	static_assert(offsetof(GrassBladeSimState, prevTipOffsetAndTileHash) == 16);
	static_assert(sizeof(GrassBladeSimState) == 32);

	// Output instance record written by grass_cull.comp and consumed by grass_instanced.vert.
	// std430-aligned: 64 bytes.
	struct GrassVisibleBlade
	{
		alignas(16) Vector4 v0AndWidth;	   // xyz = world root v0, w = blade width
		alignas(16) Vector4 v1AndHeight;   // xyz = world control point v1, w = blade height
		alignas(16) Vector4 v2AndAngle;	   // xyz = world tip v2, w = orientation angle (rad)
		alignas(16) Vector4 prevV2AndColor; // xyz = previous frame world tip v2, w = packed color (hueVar, stiffness, phase)
	};
	static_assert(offsetof(GrassVisibleBlade, v0AndWidth) == 0);
	static_assert(offsetof(GrassVisibleBlade, v1AndHeight) == 16);
	static_assert(offsetof(GrassVisibleBlade, v2AndAngle) == 32);
	static_assert(offsetof(GrassVisibleBlade, prevV2AndColor) == 48);
	static_assert(sizeof(GrassVisibleBlade) == 64);

	// std140-aligned uniform buffer shared by grass_simulate.comp, grass_cull.comp, and grass_instanced.vert.
	struct GrassUniformData
	{
		alignas(16) Matrix4 viewProj;
		alignas(16) Matrix4 prevViewProj;
		alignas(16) Vector4 cameraPosAndFadeDist; // xyz = cameraPosition, w = grassFadeDistance
		alignas(16) Vector4 heightfieldBounds;	  // x = originX, y = originZ, z = extentX, w = extentZ
		alignas(16) Vector4 windParams;			  // x = time, y = deltaTime, z = windStrength, w = windSpeed
		alignas(16) Vector4 cullParams;			  // x = orientationThreshold, y = hiZDepthBias, z = densityScale, w = collisionDecayRate
		alignas(16) Vector4 screenAndTileParams;  // x = screenWidth, y = screenHeight, z = tileSizeM, w = waterLevel
		int32_t	 tileOriginX = 0;
		int32_t	 tileOriginZ = 0;
		uint32_t tileGridDim = GRASS_TILE_GRID_DIM;
		uint32_t bladesPerTile = GRASS_BLADES_PER_TILE;
		uint32_t hiZWidth = 1u;
		uint32_t hiZHeight = 1u;
		uint32_t hiZMipLevels = 1u;
		uint32_t flags = 0u;
		uint32_t colliderCount = 0u;
		uint32_t bladeIndexCount = GRASS_BLADE_INDEX_COUNT;
		uint32_t distanceLevels = 8u;
		float	 cameraNearPlane = 0.1f;
		alignas(16) Vector4 colliders[MAX_GRASS_COLLIDERS]{}; // xyz = world center, w = radius
		// Unified wind state (issue #92).
		alignas(16) Vector4 windDirectionAndSpeed = Vector4(0.8211f, 0.0f, 0.5708f, 4.5f); // xyz = dir, w = speed (m/s)
		alignas(16) Vector4 windGustParams = Vector4(0.45f, 0.35f, 0.0f, 0.0f);			   // x = strength, y = freq, z = currentFactor, w = windTime
		alignas(16) Vector4 windTurbulenceParams = Vector4(0.35f, 0.08f, 0.45f, 0.0f);	   // x = amp, y = scale, z = timeScale, w = overrideActive
	};
	static_assert(offsetof(GrassUniformData, viewProj) == 0);
	static_assert(offsetof(GrassUniformData, prevViewProj) == 64);
	static_assert(offsetof(GrassUniformData, cameraPosAndFadeDist) == 128);
	static_assert(offsetof(GrassUniformData, heightfieldBounds) == 144);
	static_assert(offsetof(GrassUniformData, windParams) == 160);
	static_assert(offsetof(GrassUniformData, cullParams) == 176);
	static_assert(offsetof(GrassUniformData, screenAndTileParams) == 192);
	static_assert(offsetof(GrassUniformData, tileOriginX) == 208);
	static_assert(offsetof(GrassUniformData, tileOriginZ) == 212);
	static_assert(offsetof(GrassUniformData, tileGridDim) == 216);
	static_assert(offsetof(GrassUniformData, bladesPerTile) == 220);
	static_assert(offsetof(GrassUniformData, hiZWidth) == 224);
	static_assert(offsetof(GrassUniformData, hiZHeight) == 228);
	static_assert(offsetof(GrassUniformData, hiZMipLevels) == 232);
	static_assert(offsetof(GrassUniformData, flags) == 236);
	static_assert(offsetof(GrassUniformData, colliderCount) == 240);
	static_assert(offsetof(GrassUniformData, bladeIndexCount) == 244);
	static_assert(offsetof(GrassUniformData, distanceLevels) == 248);
	static_assert(offsetof(GrassUniformData, cameraNearPlane) == 252);
	static_assert(offsetof(GrassUniformData, colliders) == 256);
	static_assert(offsetof(GrassUniformData, windDirectionAndSpeed) == 256 + MAX_GRASS_COLLIDERS * 16);
	static_assert(offsetof(GrassUniformData, windGustParams) == 256 + MAX_GRASS_COLLIDERS * 16 + 16);
	static_assert(offsetof(GrassUniformData, windTurbulenceParams) == 256 + MAX_GRASS_COLLIDERS * 16 + 32);
	static_assert(sizeof(GrassUniformData) == 256 + MAX_GRASS_COLLIDERS * 16 + 48);

	// Atomic counters written by grass_cull.comp for profiling / telemetry.
	struct GrassCullStats
	{
		uint32_t totalCandidates = 0u;
		uint32_t visibleBlades = 0u;
		uint32_t culledByDensityLod = 0u;
		uint32_t culledByFrustum = 0u;
		uint32_t culledByOrientation = 0u;
		uint32_t culledByDistance = 0u;
		uint32_t culledByOcclusion = 0u;
		uint32_t _pad = 0u;
	};
	static_assert(sizeof(GrassCullStats) == 32);
}

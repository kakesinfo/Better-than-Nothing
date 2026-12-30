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

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace BetterThanNothing
{
	struct TerrainFlattenZone
	{
		float minX = -19.4f;
		float maxX = 18.2f;
		float minZ = -12.0f;
		float maxZ = 11.2f;
		float targetHeight = -0.18f;
		float blendMargin = 8.0f;
	};

	struct TerrainWaterBasin
	{
		float centerX = 0.0f;
		float centerZ = 0.0f;
		float radiusX = 24.0f;
		float radiusZ = 20.0f;
		float depth = 2.6f;
		float blendMargin = 10.0f;
	};

	struct TerrainLayerTextures
	{
		std::string albedoPath;
		std::string normalPath;
		std::string roughnessPath;
	};

	struct TerrainConfig
	{
		uint32_t seed = 4207u;
		int32_t	 chunkMinX = -16;
		int32_t	 chunkMaxX = 15;
		int32_t	 chunkMinZ = -16;
		int32_t	 chunkMaxZ = 15;
		float	 chunkSize = 64.0f;
		uint32_t quadsPerChunk = 8u;
		uint32_t heightfieldResolution = 1024u;
		float	 waterLevel = -1.60f;
		float	 hillAmplitude = 9.5f;
		float	 mountainAmplitude = 60.0f;
		float	 hillFrequency = 0.015f;

		TerrainFlattenZone					sponzaPlateau{};
		std::vector<TerrainWaterBasin>		waterBasins;
		std::array<TerrainLayerTextures, 8> layers{};

		[[nodiscard]] static TerrainConfig CreateSponzaLandscapeDefaults()
		{
			TerrainConfig cfg{};
			cfg.seed = 4207u;
			cfg.chunkMinX = -16;
			cfg.chunkMaxX = 15;
			cfg.chunkMinZ = -16;
			cfg.chunkMaxZ = 15;
			cfg.chunkSize = 64.0f;
			cfg.quadsPerChunk = 8u;
			cfg.heightfieldResolution = 1024u;
			cfg.waterLevel = -1.60f;
			cfg.hillAmplitude = 9.5f;
			cfg.mountainAmplitude = 60.0f;
			cfg.hillFrequency = 0.015f;

			cfg.sponzaPlateau = {
				.minX = -19.4f,
				.maxX = 18.2f,
				.minZ = -12.0f,
				.maxZ = 11.2f,
				.targetHeight = -0.18f,
				.blendMargin = 13.0f,
			};

			// Distant lakes sit in the rolling-hills band (radial ~290-360m,
			// ringMask < 0.35) rather than the full-mountain zone, with wide
			// blend margins so shores stay gentle instead of crater-like.
			cfg.waterBasins = {
				{.centerX = 48.0f, .centerZ = -20.0f, .radiusX = 28.0f, .radiusZ = 22.0f, .depth = 4.8f, .blendMargin = 10.0f},
				{.centerX = -230.0f, .centerZ = 170.0f, .radiusX = 90.0f, .radiusZ = 70.0f, .depth = 5.0f, .blendMargin = 30.0f},
				{.centerX = 280.0f, .centerZ = -210.0f, .radiusX = 110.0f, .radiusZ = 85.0f, .depth = 6.0f, .blendMargin = 35.0f},
				{.centerX = -280.0f, .centerZ = -230.0f, .radiusX = 130.0f, .radiusZ = 100.0f, .depth = 7.0f, .blendMargin = 40.0f},
			};

			// 0: Sand/Shore (Ground049A), 1: Grass (Grass002), 2: Dirt (Ground071), 3: Mossy Rock (Ground086), 4: Gravel (Ground108)
			// 5: Grass001, 6: Grass003, 7: Grass004. Grass variants share the base grass splat weight in the shader.
			cfg.layers[0] = {".assets/Ground049A_8K-JPG/Ground049A_8K-JPG_Color.jpg", ".assets/Ground049A_8K-JPG/Ground049A_8K-JPG_NormalGL.jpg", ".assets/Ground049A_8K-JPG/Ground049A_8K-JPG_Roughness.jpg"};
			cfg.layers[1] = {".assets/Grass002_8K-JPG/Grass002_8K-JPG_Color.jpg", ".assets/Grass002_8K-JPG/Grass002_8K-JPG_NormalGL.jpg", ".assets/Grass002_8K-JPG/Grass002_8K-JPG_Roughness.jpg"};
			cfg.layers[2] = {".assets/Ground071_8K-JPG/Ground071_8K-JPG_Color.jpg", ".assets/Ground071_8K-JPG/Ground071_8K-JPG_NormalGL.jpg", ".assets/Ground071_8K-JPG/Ground071_8K-JPG_Roughness.jpg"};
			cfg.layers[3] = {".assets/Ground086_8K-JPG/Ground086_8K-JPG_Color.jpg", ".assets/Ground086_8K-JPG/Ground086_8K-JPG_NormalGL.jpg", ".assets/Ground086_8K-JPG/Ground086_8K-JPG_Roughness.jpg"};
			cfg.layers[4] = {".assets/Ground108_8K-JPG/Ground108_8K-JPG_Color.jpg", ".assets/Ground108_8K-JPG/Ground108_8K-JPG_NormalGL.jpg", ".assets/Ground108_8K-JPG/Ground108_8K-JPG_Roughness.jpg"};
			cfg.layers[5] = {".assets/Grass001_8K-JPG/Grass001_8K-JPG_Color.jpg", ".assets/Grass001_8K-JPG/Grass001_8K-JPG_NormalGL.jpg", ".assets/Grass001_8K-JPG/Grass001_8K-JPG_Roughness.jpg"};
			cfg.layers[6] = {".assets/Grass003_8K-JPG/Grass003_8K-JPG_Color.jpg", ".assets/Grass003_8K-JPG/Grass003_8K-JPG_NormalGL.jpg", ".assets/Grass003_8K-JPG/Grass003_8K-JPG_Roughness.jpg"};
			cfg.layers[7] = {".assets/Grass004_8K-JPG/Grass004_8K-JPG_Color.jpg", ".assets/Grass004_8K-JPG/Grass004_8K-JPG_NormalGL.jpg", ".assets/Grass004_8K-JPG/Grass004_8K-JPG_Roughness.jpg"};

			return cfg;
		}
	};

	struct TreeScatterConfig
	{
		uint32_t	targetCount = 400u;
		float		minSpacing = 12.0f;
		float		exclusionMinX = -23.5f;
		float		exclusionMaxX = 22.5f;
		float		exclusionMinZ = -16.5f;
		float		exclusionMaxZ = 15.5f;
		float		maxSlope = 0.36f;
		float		minScale = 0.45f;
		float		maxScale = 0.95f;
		uint32_t	seed = 9001u;
		std::string modelPath = ".assets/tree_elm/scene.gltf";
	};
}

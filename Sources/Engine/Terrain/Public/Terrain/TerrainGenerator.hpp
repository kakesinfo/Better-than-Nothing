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

#include <Data/Graphics/MeshData.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>
#include <Terrain/TerrainConfig.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace BetterThanNothing
{
	class JobSystem;

	struct TerrainHeightfieldData
	{
		uint32_t		   width = 0;
		uint32_t		   height = 0;
		float			   originX = 0.0f;
		float			   originZ = 0.0f;
		float			   extentX = 0.0f;
		float			   extentZ = 0.0f;
		std::vector<float> heights;
	};

	// Terrain-covering grass density map (Boulanger et al. 2009, issue #57 B4).
	// Each texel stores density in [0, 1]; supports bilinear sampling and circle brush painting.
	struct GrassDensityMapData
	{
		uint32_t		   width = 0;
		uint32_t		   height = 0;
		float			   originX = 0.0f;
		float			   originZ = 0.0f;
		float			   extentX = 0.0f;
		float			   extentZ = 0.0f;
		std::vector<float> densities;

		[[nodiscard]] float Sample(float worldX, float worldZ) const noexcept;
		void				PaintCircle(float worldX, float worldZ, float radius, float targetDensity, float falloff = 0.5f) noexcept;
	};

	class TerrainGenerator
	{
	public:
		explicit TerrainGenerator(const TerrainConfig& config = TerrainConfig::CreateSponzaLandscapeDefaults());

		[[nodiscard]] const TerrainConfig& GetConfig() const noexcept { return m_config; }

		[[nodiscard]] float				   SampleHeight(float worldX, float worldZ) const;
		// Depth stored in the generated water mesh: clamped at each corner and
		// interpolated over the same two triangles as GenerateWaterChunkMesh.
		[[nodiscard]] float				   SampleWaterDepth(float worldX, float worldZ) const;
		[[nodiscard]] Vector3			   SampleNormal(float worldX, float worldZ) const;
		[[nodiscard]] float				   SampleSlope(float worldX, float worldZ) const;
		// Base biome weights: sand, shared grass, dirt, mossy rock and gravel.
		// The terrain shader splits the shared grass weight between all grass variants.
		[[nodiscard]] std::array<float, 5> ComputeSplatWeights(float worldX, float worldZ, float height, float slope) const;

		[[nodiscard]] MeshData GenerateChunkMesh(int32_t chunkX, int32_t chunkZ) const;
		[[nodiscard]] MeshData GenerateWaterChunkMesh(int32_t chunkX, int32_t chunkZ) const;
		[[nodiscard]] MeshData GenerateGrassChunkMesh(int32_t chunkX, int32_t chunkZ) const;
		[[nodiscard]] TerrainHeightfieldData BakeHeightfield(JobSystem* jobSystem = nullptr) const;
		[[nodiscard]] GrassDensityMapData	 BakeGrassDensityMap(uint32_t resolution = 512u, JobSystem* jobSystem = nullptr) const;

	private:
		TerrainConfig m_config;
	};

	// Baked water velocity (mesh color.yz). Blending velocities rather than
	// normalized directions keeps opposing gradients continuous through zero.
	[[nodiscard]] Vector2 ComputeWaterFlowVelocity(const Vector2& gradient) noexcept;
}

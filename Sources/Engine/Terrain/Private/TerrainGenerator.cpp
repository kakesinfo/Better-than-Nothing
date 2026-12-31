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

#include <Common/JobSystem.hpp>
#include <Terrain/Noise.hpp>
#include <Terrain/TerrainGenerator.hpp>
#include <algorithm>
#include <cmath>

namespace BetterThanNothing
{
	TerrainGenerator::TerrainGenerator(const TerrainConfig& config)
		: m_config(config)
	{
	}

	float TerrainGenerator::SampleHeight(const float worldX, const float worldZ) const
	{
		const float freq = m_config.hillFrequency;
		const float warpX = FBM2D(worldX * freq * 0.65f + 13.7f, worldZ * freq * 0.65f - 7.3f, 3, 2.0f, 0.5f, m_config.seed + 17u) * 14.0f;
		const float warpZ = FBM2D(worldX * freq * 0.65f - 21.4f, worldZ * freq * 0.65f + 19.1f, 3, 2.0f, 0.5f, m_config.seed + 53u) * 14.0f;
		const float wx = worldX + warpX;
		const float wz = worldZ + warpZ;

		const float hills = FBM2D(wx * freq, wz * freq, 5, 2.04f, 0.48f, m_config.seed);
		const float detail = FBM2D(worldX * freq * 3.8f, worldZ * freq * 3.8f, 3, 2.1f, 0.45f, m_config.seed + 311u);
		const float radialDist = std::sqrt(worldX * worldX + worldZ * worldZ);
		// Mountain ring scaled for the 2km x 2km terrain (issue #43): hills and
		// the Sponza plateau occupy the inner ~150m, ridges build up between
		// 150m and 700m, then stay at full strength out to the terrain edge.
		// Distant peaks are what make the Bruneton aerial perspective visible.
		const float ringMask = QuinticSmoothstep(std::clamp((radialDist - 150.0f) / (700.0f - 150.0f), 0.0f, 1.0f));
		const float ridges = RidgedFBM2D(wx * freq * 0.72f, wz * freq * 0.72f, 4, 2.05f, 0.5f, m_config.seed + 733u);

		float height = hills * m_config.hillAmplitude + detail * 1.15f + ringMask * ridges * m_config.mountainAmplitude;

		for (const TerrainWaterBasin& basin : m_config.waterBasins)
		{
			const float dx = (worldX - basin.centerX) / std::max(basin.radiusX, 1e-3f);
			const float dz = (worldZ - basin.centerZ) / std::max(basin.radiusZ, 1e-3f);
			const float normDist = std::sqrt(dx * dx + dz * dz);
			const float outerRadius = 1.0f + basin.blendMargin / std::max(std::min(basin.radiusX, basin.radiusZ), 1.0f);
			if (normDist < outerRadius)
			{
				const float t = QuinticSmoothstep(1.0f - std::clamp((normDist - 1.0f) / std::max(outerRadius - 1.0f, 1e-3f), 0.0f, 1.0f));
				const float basinBottom = m_config.waterLevel - basin.depth;
				height = height + t * (std::min(height, basinBottom) - height);
			}
		}

		const TerrainFlattenZone& flat = m_config.sponzaPlateau;
		const float				  dx = std::max({flat.minX - worldX, 0.0f, worldX - flat.maxX});
		const float				  dz = std::max({flat.minZ - worldZ, 0.0f, worldZ - flat.maxZ});
		const float				  distToBox = std::sqrt(dx * dx + dz * dz);
		if (distToBox < flat.blendMargin)
		{
			const float t = QuinticSmoothstep(1.0f - std::clamp(distToBox / std::max(flat.blendMargin, 1e-3f), 0.0f, 1.0f));
			height = height + t * (flat.targetHeight - height);
		}

		return height;
	}

	float TerrainGenerator::SampleWaterDepth(const float worldX, const float worldZ) const
	{
		const uint32_t quads = std::max(m_config.quadsPerChunk, 1u);
		const float step = m_config.chunkSize / static_cast<float>(quads);
		if (step <= 0.0f || !std::isfinite(worldX) || !std::isfinite(worldZ))
			return 0.0f;

		// TerrainBuilder generates only the configured inclusive chunk rectangle.
		// Do not invent natural water outside the meshes that can actually render it.
		const float minWorldX = static_cast<float>(m_config.chunkMinX) * m_config.chunkSize;
		const float maxWorldX = static_cast<float>(m_config.chunkMaxX + 1) * m_config.chunkSize;
		const float minWorldZ = static_cast<float>(m_config.chunkMinZ) * m_config.chunkSize;
		const float maxWorldZ = static_cast<float>(m_config.chunkMaxZ + 1) * m_config.chunkSize;
		if (worldX < minWorldX || worldX > maxWorldX || worldZ < minWorldZ || worldZ > maxWorldZ)
			return 0.0f;

		const float x0 = std::floor(worldX / step) * step;
		const float z0 = std::floor(worldZ / step) * step;
		const float x1 = x0 + step;
		const float z1 = z0 + step;
		const float u = std::clamp((worldX - x0) / step, 0.0f, 1.0f);
		const float v = std::clamp((worldZ - z0) / step, 0.0f, 1.0f);

		auto cornerDepth = [this](const float x, const float z) {
			return std::max(m_config.waterLevel - SampleHeight(x, z), 0.0f);
		};
		const float d00 = cornerDepth(x0, z0);
		const float d10 = cornerDepth(x1, z0);
		const float d01 = cornerDepth(x0, z1);
		const float d11 = cornerDepth(x1, z1);

		// GenerateWaterChunkMesh emits (00, 01, 10) and (10, 01, 11).
		// Reproduce its barycentric interpolation instead of sampling the analytic
		// height at the camera, which can disagree inside a small depression.
		if (u + v <= 1.0f)
			return d00 * (1.0f - u - v) + d01 * v + d10 * u;
		return d10 * (1.0f - v) + d01 * (1.0f - u) + d11 * (u + v - 1.0f);
	}

	Vector3 TerrainGenerator::SampleNormal(const float worldX, const float worldZ) const
	{
		constexpr float eps = 0.25f;
		const float		hL = SampleHeight(worldX - eps, worldZ);
		const float		hR = SampleHeight(worldX + eps, worldZ);
		const float		hD = SampleHeight(worldX, worldZ - eps);
		const float		hU = SampleHeight(worldX, worldZ + eps);
		return Vector3(hL - hR, 2.0f * eps, hD - hU).Normalized();
	}

	float TerrainGenerator::SampleSlope(const float worldX, const float worldZ) const
	{
		return std::clamp(1.0f - SampleNormal(worldX, worldZ).GetY(), 0.0f, 1.0f);
	}

	std::array<float, 5> TerrainGenerator::ComputeSplatWeights(const float worldX, const float worldZ, const float height, const float slope) const
	{
		const float noiseVal = FBM2D(worldX * 0.05f, worldZ * 0.05f, 3, 2.0f, 0.5f, m_config.seed + 313u) * 0.5f + 0.5f;

		const float rock = QuinticSmoothstep(std::clamp((slope - 0.18f) / 0.22f, 0.0f, 1.0f));
		const float sand = QuinticSmoothstep(1.0f - std::clamp((height - (m_config.waterLevel + 0.35f)) / 0.65f, 0.0f, 1.0f));
		const float gravel = rock * QuinticSmoothstep(std::clamp((slope - 0.30f) / 0.20f, 0.0f, 1.0f));
		const float mossyRock = rock - gravel;
		const float dirt = QuinticSmoothstep(std::clamp((noiseVal - 0.55f) / 0.35f, 0.0f, 1.0f)) * (1.0f - rock) * 0.55f;
		const float grass = std::max(0.0f, 1.0f - std::min(1.0f, sand + dirt + mossyRock + gravel));

		// Base biomes [0: Sand, 1: shared Grass, 2: Dirt, 3: MossyRock, 4: Gravel].
		// Grass001/002/003/004 are blended from the shared grass weight in the shader.
		std::array<float, 5> weights = {sand, grass, dirt, mossyRock, gravel};
		const float			 sum = weights[0] + weights[1] + weights[2] + weights[3] + weights[4];
		if (sum > 1e-5f)
		{
			for (float& w : weights)
				w /= sum;
		}
		else
		{
			weights = {0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
		}
		return weights;
	}

	MeshData TerrainGenerator::GenerateChunkMesh(const int32_t chunkX, const int32_t chunkZ) const
	{
		MeshData	   mesh{};
		const uint32_t quads = m_config.quadsPerChunk;
		const uint32_t vertsPerSide = quads + 1u;
		const float	   step = m_config.chunkSize / static_cast<float>(quads);
		const float	   originX = static_cast<float>(chunkX) * m_config.chunkSize;
		const float	   originZ = static_cast<float>(chunkZ) * m_config.chunkSize;

		mesh.vertices.reserve(static_cast<size_t>(vertsPerSide) * vertsPerSide);
		mesh.indices.reserve(static_cast<size_t>(quads) * quads * 6u);

		for (uint32_t z = 0; z <= quads; ++z)
		{
			for (uint32_t x = 0; x <= quads; ++x)
			{
				const float				   wx = originX + static_cast<float>(x) * step;
				const float				   wz = originZ + static_cast<float>(z) * step;
				const float				   wy = SampleHeight(wx, wz);
				const Vector3			   normal = SampleNormal(wx, wz);
				const float				   slope = std::clamp(1.0f - normal.GetY(), 0.0f, 1.0f);
				const std::array<float, 5> splat = ComputeSplatWeights(wx, wz, wy, slope);

				VertexData v{};
				v.position = Vector3(wx, wy, wz);
				v.normal = normal;
				v.uv = Vector2(wx * 0.25f, wz * 0.25f);
				v.color = Vector3(splat[0], splat[1], splat[2]);
				mesh.vertices.push_back(v);
			}
		}

		for (uint32_t z = 0; z < quads; ++z)
		{
			for (uint32_t x = 0; x < quads; ++x)
			{
				const uint32_t i0 = z * vertsPerSide + x;
				const uint32_t i1 = i0 + 1u;
				const uint32_t i2 = i0 + vertsPerSide;
				const uint32_t i3 = i2 + 1u;

				mesh.indices.push_back(i0);
				mesh.indices.push_back(i2);
				mesh.indices.push_back(i1);

				mesh.indices.push_back(i1);
				mesh.indices.push_back(i2);
				mesh.indices.push_back(i3);
			}
		}

		return mesh;
	}

	Vector2 ComputeWaterFlowVelocity(const Vector2& gradient) noexcept
	{
		const float gradLen = gradient.Magnitude();
		const float flowSpeed = std::clamp(gradLen * 2.0f, 0.15f, 1.0f);
		const Vector2 fallback = Vector2(0.85f, 0.52f).Normalized();
		const float blend = std::clamp((gradLen - 0.001f) / 0.009f, 0.0f, 1.0f);
		const float downhillWeight = blend * blend * (3.0f - 2.0f * blend);
		const Vector2 downhill = -gradient.Normalized();
		return Vector2::Lerp(fallback * flowSpeed, downhill * flowSpeed, downhillWeight);
	}

	MeshData TerrainGenerator::GenerateWaterChunkMesh(const int32_t chunkX, const int32_t chunkZ) const
	{
		MeshData	   mesh{};
		const uint32_t quads = m_config.quadsPerChunk;
		const float	   step = m_config.chunkSize / static_cast<float>(quads);
		const float	   originX = static_cast<float>(chunkX) * m_config.chunkSize;
		const float	   originZ = static_cast<float>(chunkZ) * m_config.chunkSize;
		const float	   waterY = m_config.waterLevel;

		for (uint32_t z = 0; z < quads; ++z)
		{
			for (uint32_t x = 0; x < quads; ++x)
			{
				const float x0 = originX + static_cast<float>(x) * step;
				const float x1 = x0 + step;
				const float z0 = originZ + static_cast<float>(z) * step;
				const float z1 = z0 + step;
				const float xm = 0.5f * (x0 + x1);
				const float zm = 0.5f * (z0 + z1);

				const float h00 = SampleHeight(x0, z0);
				const float h10 = SampleHeight(x1, z0);
				const float h01 = SampleHeight(x0, z1);
				const float h11 = SampleHeight(x1, z1);

				// Test a 3x3 grid inside each coarse quad so shallow shoreline coves
				// dipping below waterY between the 4 corners are not culled away.
				const float minH = std::min({
					h00, h10, h01, h11,
					SampleHeight(xm, z0), SampleHeight(xm, z1),
					SampleHeight(x0, zm), SampleHeight(x1, zm),
					SampleHeight(xm, zm)
				});
				if (minH > waterY + 0.35f)
					continue;

				const uint32_t baseIdx = static_cast<uint32_t>(mesh.vertices.size());

				auto pushWaterVert = [&](const float wx, const float wz, const float terrainH) {
					// Bake a flow map into color.yz: water flows downhill along -gradient,
					// with speed scaled by the underwater terrain slope.
					constexpr float eps = 0.5f;
					const float		hL = SampleHeight(wx - eps, wz);
					const float		hR = SampleHeight(wx + eps, wz);
					const float		hD = SampleHeight(wx, wz - eps);
					const float		hU = SampleHeight(wx, wz + eps);
					const Vector2	gradient((hR - hL) / (2.0f * eps), (hU - hD) / (2.0f * eps));

					// Flat beds retain the gentle fallback drift; stronger slopes retain
					// downhill flow. The velocity blend cannot flip 180 degrees at zero.
					const Vector2 flowVelocity = ComputeWaterFlowVelocity(gradient);

					VertexData v{};
					v.position = Vector3(wx, waterY, wz);
					v.normal = Vector3(0.0f, 1.0f, 0.0f);
					v.uv = Vector2(wx * 0.1f, wz * 0.1f);
					v.color = Vector3(std::max(0.0f, waterY - terrainH), flowVelocity.GetX(), flowVelocity.GetY());
					mesh.vertices.push_back(v);
				};

				pushWaterVert(x0, z0, h00);
				pushWaterVert(x1, z0, h10);
				pushWaterVert(x0, z1, h01);
				pushWaterVert(x1, z1, h11);

				mesh.indices.push_back(baseIdx + 0u);
				mesh.indices.push_back(baseIdx + 2u);
				mesh.indices.push_back(baseIdx + 1u);

				mesh.indices.push_back(baseIdx + 1u);
				mesh.indices.push_back(baseIdx + 2u);
				mesh.indices.push_back(baseIdx + 3u);
			}
		}

		return mesh;
	}

	MeshData TerrainGenerator::GenerateGrassChunkMesh(const int32_t chunkX, const int32_t chunkZ) const
	{
		MeshData				  mesh{};
		constexpr uint32_t		  TUFTS_PER_CHUNK = 2600u;
		constexpr uint32_t		  BLADES_PER_TUFT = 4u;
		const float				  originX = static_cast<float>(chunkX) * m_config.chunkSize;
		const float				  originZ = static_cast<float>(chunkZ) * m_config.chunkSize;
		const TerrainFlattenZone& sponza = m_config.sponzaPlateau;

		// Distance-based grass density falloff (issue #43): the 2km x 2km
		// terrain has 16x more chunks than the original 256m layout. Generating
		// full-density grass in every chunk would produce 10M+ blades. Grass is
		// only visible within grassFadeDistance (~85m) of the camera anyway, so
		// we keep full density near the origin (where the camera starts) and
		// fade to zero beyond ~600m. Distant chunks keep only the terrain mesh.
		const float chunkCenterX = originX + m_config.chunkSize * 0.5f;
		const float chunkCenterZ = originZ + m_config.chunkSize * 0.5f;
		const float chunkDist = std::sqrt(chunkCenterX * chunkCenterX + chunkCenterZ * chunkCenterZ);
		constexpr float GRASS_FULL_DENSITY_RADIUS = 250.0f;
		constexpr float GRASS_ZERO_DENSITY_RADIUS = 600.0f;
		const float densityFactor = 1.0f - std::clamp(
			(chunkDist - GRASS_FULL_DENSITY_RADIUS) / (GRASS_ZERO_DENSITY_RADIUS - GRASS_FULL_DENSITY_RADIUS),
			0.0f, 1.0f);
		if (densityFactor <= 0.01f)
			return mesh;
		const uint32_t tuftsThisChunk = static_cast<uint32_t>(static_cast<float>(TUFTS_PER_CHUNK) * densityFactor);
		if (tuftsThisChunk == 0u)
			return mesh;

		const uint32_t chunkSeed = Hash2D(chunkX, chunkZ, m_config.seed + 9001u);
		SeededRng	   rng(chunkSeed);

		mesh.vertices.reserve(static_cast<size_t>(tuftsThisChunk) * BLADES_PER_TUFT * 5u);
		mesh.indices.reserve(static_cast<size_t>(tuftsThisChunk) * BLADES_PER_TUFT * 9u);

		for (uint32_t t = 0; t < tuftsThisChunk; ++t)
		{
			const float tuftX = originX + rng.NextRange(0.0f, m_config.chunkSize);
			const float tuftZ = originZ + rng.NextRange(0.0f, m_config.chunkSize);

			// Exclude Sponza interior
			if (tuftX >= sponza.minX && tuftX <= sponza.maxX && tuftZ >= sponza.minZ && tuftZ <= sponza.maxZ)
				continue;

			const float terrainY = SampleHeight(tuftX, tuftZ);
			if (terrainY < m_config.waterLevel + 0.22f)
				continue;

			const Vector3 normal = SampleNormal(tuftX, tuftZ);
			const float	  slope = std::clamp(1.0f - normal.GetY(), 0.0f, 1.0f);
			if (slope > 0.28f)
				continue;

			for (uint32_t b = 0; b < BLADES_PER_TUFT; ++b)
			{
				const float bx = tuftX + rng.NextRange(-0.18f, 0.18f);
				const float bz = tuftZ + rng.NextRange(-0.18f, 0.18f);
				if (bx >= sponza.minX - 0.05f && bx <= sponza.maxX + 0.05f && bz >= sponza.minZ - 0.05f && bz <= sponza.maxZ + 0.05f)
					continue;
				const float by = SampleHeight(bx, bz);
				if (by < m_config.waterLevel + 0.22f)
					continue;
				const float angle = rng.NextRange(0.0f, 6.2831853f);
				const float height = rng.NextRange(0.32f, 0.68f);
				const float width = rng.NextRange(0.025f, 0.045f);
				const float bend = rng.NextRange(0.06f, 0.18f);
				const float phase = rng.NextFloat();
				const float hueVar = rng.NextFloat();
				const float stiffness = rng.NextRange(0.25f, 0.95f);

				const float cosA = std::cos(angle);
				const float sinA = std::sin(angle);
				const float rx = cosA * width;
				const float rz = sinA * width;
				const float fx = -sinA * bend;
				const float fz = cosA * bend;

				const uint32_t baseIdx = static_cast<uint32_t>(mesh.vertices.size());

				auto pushVert = [&](const float px, const float py, const float pz, const float u, const float v) {
					VertexData vert{};
					vert.position = Vector3(px, py, pz);
					vert.normal = normal;
					vert.uv = Vector2(u, v);
					// Matches grass_gbuffer.vert / grass_gbuffer.frag contract:
					// r = hue variation [0..1], g = stiffness [0.25..0.95], b = random phase [0..1]
					vert.color = Vector3(hueVar, stiffness, phase);
					mesh.vertices.push_back(vert);
				};

				// 5 vertices: base L/R, mid L/R, tip
				pushVert(bx - rx, by, bz - rz, 0.0f, 0.0f);
				pushVert(bx + rx, by, bz + rz, 1.0f, 0.0f);
				pushVert(bx - rx * 0.55f + fx * 0.35f, by + height * 0.52f, bz - rz * 0.55f + fz * 0.35f, 0.0f, 0.5f);
				pushVert(bx + rx * 0.55f + fx * 0.35f, by + height * 0.52f, bz + rz * 0.55f + fz * 0.35f, 1.0f, 0.5f);
				pushVert(bx + fx, by + height, bz + fz, 0.5f, 1.0f);

				// 9 indices (3 triangles)
				mesh.indices.push_back(baseIdx + 0u);
				mesh.indices.push_back(baseIdx + 2u);
				mesh.indices.push_back(baseIdx + 1u);

				mesh.indices.push_back(baseIdx + 1u);
				mesh.indices.push_back(baseIdx + 2u);
				mesh.indices.push_back(baseIdx + 3u);

				mesh.indices.push_back(baseIdx + 2u);
				mesh.indices.push_back(baseIdx + 4u);
				mesh.indices.push_back(baseIdx + 3u);
			}
		}

		return mesh;
	}

	TerrainHeightfieldData TerrainGenerator::BakeHeightfield(JobSystem* jobSystem) const
	{
		TerrainHeightfieldData hf{};
		const uint32_t		   res = std::max(m_config.heightfieldResolution, 2u);
		hf.width = res;
		hf.height = res;
		hf.originX = static_cast<float>(m_config.chunkMinX) * m_config.chunkSize;
		hf.originZ = static_cast<float>(m_config.chunkMinZ) * m_config.chunkSize;
		hf.extentX = static_cast<float>(m_config.chunkMaxX - m_config.chunkMinX + 1) * m_config.chunkSize;
		hf.extentZ = static_cast<float>(m_config.chunkMaxZ - m_config.chunkMinZ + 1) * m_config.chunkSize;
		hf.heights.resize(static_cast<size_t>(res) * static_cast<size_t>(res));

		const float invRes = 1.0f / static_cast<float>(res - 1u);
		auto		bakeRow = [&](const uint32_t z) {
			const float wz = hf.originZ + static_cast<float>(z) * invRes * hf.extentZ;
			for (uint32_t x = 0; x < res; ++x)
			{
				const float wx = hf.originX + static_cast<float>(x) * invRes * hf.extentX;
				hf.heights[static_cast<size_t>(z) * res + x] = SampleHeight(wx, wz);
			}
		};

		if (jobSystem && res > 1u)
			jobSystem->ParallelFor(res, bakeRow);
		else
			for (uint32_t z = 0; z < res; ++z)
				bakeRow(z);

		return hf;
	}

	float GrassDensityMapData::Sample(const float worldX, const float worldZ) const noexcept
	{
		if (width < 2u || height < 2u || extentX <= 0.0f || extentZ <= 0.0f || densities.size() < static_cast<size_t>(width) * height)
			return 0.0f;

		const float u = std::clamp((worldX - originX) / extentX, 0.0f, 1.0f);
		const float v = std::clamp((worldZ - originZ) / extentZ, 0.0f, 1.0f);
		const float fx = u * static_cast<float>(width - 1u);
		const float fz = v * static_cast<float>(height - 1u);
		const uint32_t x0 = static_cast<uint32_t>(std::floor(fx));
		const uint32_t z0 = static_cast<uint32_t>(std::floor(fz));
		const uint32_t x1 = std::min(x0 + 1u, width - 1u);
		const uint32_t z1 = std::min(z0 + 1u, height - 1u);
		const float	   tx = fx - static_cast<float>(x0);
		const float	   tz = fz - static_cast<float>(z0);

		const float d00 = densities[static_cast<size_t>(z0) * width + x0];
		const float d10 = densities[static_cast<size_t>(z0) * width + x1];
		const float d01 = densities[static_cast<size_t>(z1) * width + x0];
		const float d11 = densities[static_cast<size_t>(z1) * width + x1];
		const float top = d00 + (d10 - d00) * tx;
		const float bot = d01 + (d11 - d01) * tx;
		return std::clamp(top + (bot - top) * tz, 0.0f, 1.0f);
	}

	void GrassDensityMapData::PaintCircle(const float worldX, const float worldZ, const float radius, const float targetDensity, const float falloff) noexcept
	{
		if (width < 2u || height < 2u || extentX <= 0.0f || extentZ <= 0.0f || radius <= 0.0f || densities.size() < static_cast<size_t>(width) * height)
			return;

		const float clampedTarget = std::clamp(targetDensity, 0.0f, 1.0f);
		const float clampedFalloff = std::clamp(falloff, 0.01f, 1.0f);
		const float innerRadius = radius * (1.0f - clampedFalloff);
		const float stepX = extentX / static_cast<float>(width - 1u);
		const float stepZ = extentZ / static_cast<float>(height - 1u);

		const int32_t minX = std::clamp(static_cast<int32_t>(std::floor((worldX - radius - originX) / stepX)), 0, static_cast<int32_t>(width - 1u));
		const int32_t maxX = std::clamp(static_cast<int32_t>(std::ceil((worldX + radius - originX) / stepX)), 0, static_cast<int32_t>(width - 1u));
		const int32_t minZ = std::clamp(static_cast<int32_t>(std::floor((worldZ - radius - originZ) / stepZ)), 0, static_cast<int32_t>(height - 1u));
		const int32_t maxZ = std::clamp(static_cast<int32_t>(std::ceil((worldZ + radius - originZ) / stepZ)), 0, static_cast<int32_t>(height - 1u));

		for (int32_t z = minZ; z <= maxZ; ++z)
		{
			const float wz = originZ + static_cast<float>(z) * stepZ;
			for (int32_t x = minX; x <= maxX; ++x)
			{
				const float wx = originX + static_cast<float>(x) * stepX;
				const float dx = wx - worldX;
				const float dz = wz - worldZ;
				const float dist = std::sqrt(dx * dx + dz * dz);
				if (dist > radius)
					continue;
				float weight = 1.0f;
				if (dist > innerRadius)
				{
					const float t = std::clamp((dist - innerRadius) / std::max(radius - innerRadius, 1e-4f), 0.0f, 1.0f);
					weight = 1.0f - QuinticSmoothstep(t);
				}
				float& cell = densities[static_cast<size_t>(z) * width + static_cast<size_t>(x)];
				cell = std::clamp(cell + (clampedTarget - cell) * weight, 0.0f, 1.0f);
			}
		}
	}

	GrassDensityMapData TerrainGenerator::BakeGrassDensityMap(const uint32_t resolution, JobSystem* jobSystem) const
	{
		GrassDensityMapData dm{};
		const uint32_t		res = std::max(resolution, 2u);
		dm.width = res;
		dm.height = res;
		dm.originX = static_cast<float>(m_config.chunkMinX) * m_config.chunkSize;
		dm.originZ = static_cast<float>(m_config.chunkMinZ) * m_config.chunkSize;
		dm.extentX = static_cast<float>(m_config.chunkMaxX - m_config.chunkMinX + 1) * m_config.chunkSize;
		dm.extentZ = static_cast<float>(m_config.chunkMaxZ - m_config.chunkMinZ + 1) * m_config.chunkSize;
		dm.densities.resize(static_cast<size_t>(res) * static_cast<size_t>(res), 0.0f);

		const TerrainFlattenZone& sponza = m_config.sponzaPlateau;
		const float				  invRes = 1.0f / static_cast<float>(res - 1u);

		auto bakeRow = [&](const uint32_t z) {
			const float wz = dm.originZ + static_cast<float>(z) * invRes * dm.extentZ;
			for (uint32_t x = 0; x < res; ++x)
			{
				const float wx = dm.originX + static_cast<float>(x) * invRes * dm.extentX;
				if (wx >= sponza.minX && wx <= sponza.maxX && wz >= sponza.minZ && wz <= sponza.maxZ)
				{
					dm.densities[static_cast<size_t>(z) * res + x] = 0.0f;
					continue;
				}

				const float h = SampleHeight(wx, wz);
				if (h < m_config.waterLevel + 0.22f)
				{
					dm.densities[static_cast<size_t>(z) * res + x] = 0.0f;
					continue;
				}

				const float slope = SampleSlope(wx, wz);
				if (slope > 0.28f)
				{
					dm.densities[static_cast<size_t>(z) * res + x] = 0.0f;
					continue;
				}

				const auto	splat = ComputeSplatWeights(wx, wz, h, slope);
				const float grassWeight = splat[1];
				const float shoreFade = QuinticSmoothstep(std::clamp((h - (m_config.waterLevel + 0.22f)) / 0.85f, 0.0f, 1.0f));
				const float slopeFade = 1.0f - QuinticSmoothstep(std::clamp((slope - 0.14f) / 0.14f, 0.0f, 1.0f));
				const float meadowNoise = 0.55f + 0.45f * std::clamp(FBM2D(wx * 0.035f, wz * 0.035f, 3, 2.0f, 0.5f, m_config.seed + 1103u) * 0.5f + 0.5f, 0.0f, 1.0f);
				dm.densities[static_cast<size_t>(z) * res + x] = std::clamp(grassWeight * shoreFade * slopeFade * meadowNoise, 0.0f, 1.0f);
			}
		};

		if (jobSystem && res > 1u)
			jobSystem->ParallelFor(res, bakeRow);
		else
			for (uint32_t z = 0; z < res; ++z)
				bakeRow(z);

		return dm;
	}
}

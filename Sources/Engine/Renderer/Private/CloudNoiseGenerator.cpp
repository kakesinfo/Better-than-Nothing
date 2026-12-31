/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#include <Renderer/CloudNoiseGenerator.hpp>

#include <Common/JobSystem.hpp>
#include <Common/Random.hpp>
#include <algorithm>
#include <cmath>

namespace BetterThanNothing
{
	namespace
	{
		float SmoothFade(const float t)
		{
			return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
		}

		float Lerp(const float a, const float b, const float t)
		{
			return a + (b - a) * t;
		}

		// ---------------------------------------------------------------------------
		// Tileable 3D Perlin noise.
		// The gradient lattice wraps at `period` cells so the noise tiles seamlessly.
		// ---------------------------------------------------------------------------

		struct PerlinLattice
		{
			std::vector<float> gradients; // period³ * 3
			int				  period = 0;

			explicit PerlinLattice(const int p, SeededRng& rng) : period(p)
			{
				gradients.resize(static_cast<size_t>(p) * p * p * 3);
				for (size_t i = 0; i < gradients.size(); i += 3)
				{
					// Random point on unit sphere (reject method)
					float x, y, z, len;
					do
					{
						x = rng.NextRange(-1.0f, 1.0f);
						y = rng.NextRange(-1.0f, 1.0f);
						z = rng.NextRange(-1.0f, 1.0f);
						len = x * x + y * y + z * z;
					} while (len > 1.0f || len < 1e-8f);
					const float invLen = 1.0f / std::sqrt(len);
					gradients[i + 0] = x * invLen;
					gradients[i + 1] = y * invLen;
					gradients[i + 2] = z * invLen;
				}
			}

			const float* Gradient(const int x, const int y, const int z) const
			{
				const int px = ((x % period) + period) % period;
				const int py = ((y % period) + period) % period;
				const int pz = ((z % period) + period) % period;
				const size_t idx = (static_cast<size_t>(pz) * period * period +
									static_cast<size_t>(py) * period +
									static_cast<size_t>(px)) *
								   3;
				return &gradients[idx];
			}
		};

		float PerlinTileable(const PerlinLattice& lattice, const float x, const float y, const float z)
		{
			const int   xi = static_cast<int>(std::floor(x));
			const int   yi = static_cast<int>(std::floor(y));
			const int   zi = static_cast<int>(std::floor(z));
			const float xf = x - static_cast<float>(xi);
			const float yf = y - static_cast<float>(yi);
			const float zf = z - static_cast<float>(zi);

			const float u = SmoothFade(xf);
			const float v = SmoothFade(yf);
			const float w = SmoothFade(zf);

			auto dotGrad = [&](const int dx, const int dy, const int dz, const float px, const float py, const float pz) {
				const float* g = lattice.Gradient(xi + dx, yi + dy, zi + dz);
				return g[0] * px + g[1] * py + g[2] * pz;
			};

			const float n000 = dotGrad(0, 0, 0, xf, yf, zf);
			const float n100 = dotGrad(1, 0, 0, xf - 1.0f, yf, zf);
			const float n010 = dotGrad(0, 1, 0, xf, yf - 1.0f, zf);
			const float n110 = dotGrad(1, 1, 0, xf - 1.0f, yf - 1.0f, zf);
			const float n001 = dotGrad(0, 0, 1, xf, yf, zf - 1.0f);
			const float n101 = dotGrad(1, 0, 1, xf - 1.0f, yf, zf - 1.0f);
			const float n011 = dotGrad(0, 1, 1, xf, yf - 1.0f, zf - 1.0f);
			const float n111 = dotGrad(1, 1, 1, xf - 1.0f, yf - 1.0f, zf - 1.0f);

			const float nx00 = Lerp(n000, n100, u);
			const float nx10 = Lerp(n010, n110, u);
			const float nx01 = Lerp(n001, n101, u);
			const float nx11 = Lerp(n011, n111, u);
			const float nxy0 = Lerp(nx00, nx10, v);
			const float nxy1 = Lerp(nx01, nx11, v);
			return Lerp(nxy0, nxy1, w); // ~[-1, 1]
		}

		// ---------------------------------------------------------------------------
		// Tileable 3D Worley (cellular) noise.
		// Feature points live on a wrapping grid of `cells` cells per axis.
		// Returns F1 (distance to nearest feature point), normalized to [0, ~1].
		// ---------------------------------------------------------------------------

		struct WorleyLattice
		{
			std::vector<float> points; // cells³ * 3, each in [0,1) within its cell
			int				  cells = 0;

			explicit WorleyLattice(const int c, SeededRng& rng) : cells(c)
			{
				points.resize(static_cast<size_t>(c) * c * c * 3);
				for (size_t i = 0; i < points.size(); i += 3)
				{
					points[i + 0] = rng.NextFloat();
					points[i + 1] = rng.NextFloat();
					points[i + 2] = rng.NextFloat();
				}
			}

			// Feature point position in lattice space for cell (cx, cy, cz).
			void FeaturePoint(const int cx, const int cy, const int cz, float& outX, float& outY, float& outZ) const
			{
				const int px = ((cx % cells) + cells) % cells;
				const int py = ((cy % cells) + cells) % cells;
				const int pz = ((cz % cells) + cells) % cells;
				const size_t idx = (static_cast<size_t>(pz) * cells * cells +
									static_cast<size_t>(py) * cells +
									static_cast<size_t>(px)) *
								   3;
				outX = static_cast<float>(cx) + points[idx + 0];
				outY = static_cast<float>(cy) + points[idx + 1];
				outZ = static_cast<float>(cz) + points[idx + 2];
			}
		};

		float WorleyTileable(const WorleyLattice& lattice, const float x, const float y, const float z)
		{
			const int xi = static_cast<int>(std::floor(x));
			const int yi = static_cast<int>(std::floor(y));
			const int zi = static_cast<int>(std::floor(z));

			float minDist = 1e30f;
			for (int dz = -1; dz <= 1; ++dz)
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx)
					{
						float fx, fy, fz;
						lattice.FeaturePoint(xi + dx, yi + dy, zi + dz, fx, fy, fz);
						const float ddx = fx - x;
						const float ddy = fy - y;
						const float ddz = fz - z;
						const float d = ddx * ddx + ddy * ddy + ddz * ddz;
						if (d < minDist)
							minDist = d;
					}
			return std::sqrt(minDist); // [0, ~1.7]
		}

		uint8_t ToByte(const float v)
		{
			return static_cast<uint8_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
		}

		// ---------------------------------------------------------------------------
		// Tileable 2D value-noise FBM for the coverage map (cheaper than Perlin,
		// sufficient for low-frequency weather patterns).
		// ---------------------------------------------------------------------------

		float Hash2D(const int x, const int y, const int period, const uint32_t seed)
		{
			const int px = ((x % period) + period) % period;
			const int py = ((y % period) + period) % period;
			uint32_t  h = static_cast<uint32_t>(px) * 374761393u + static_cast<uint32_t>(py) * 668265263u + seed * 2246822519u;
			h = (h ^ (h >> 13)) * 1274126177u;
			h = h ^ (h >> 16);
			return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
		}

		float ValueNoise2DTileable(const float x, const float y, const int period, const uint32_t seed)
		{
			const int   xi = static_cast<int>(std::floor(x));
			const int   yi = static_cast<int>(std::floor(y));
			const float xf = x - static_cast<float>(xi);
			const float yf = y - static_cast<float>(yi);
			const float u = SmoothFade(xf);
			const float v = SmoothFade(yf);

			const float n00 = Hash2D(xi, yi, period, seed);
			const float n10 = Hash2D(xi + 1, yi, period, seed);
			const float n01 = Hash2D(xi, yi + 1, period, seed);
			const float n11 = Hash2D(xi + 1, yi + 1, period, seed);
			return Lerp(Lerp(n00, n10, u), Lerp(n01, n11, u), v);
		}

		float ValueFbm2DTileable(const float x, const float y, const int basePeriod, const int octaves, const uint32_t seed)
		{
			float sum = 0.0f;
			float amp = 1.0f;
			float freq = 1.0f;
			float norm = 0.0f;
			for (int o = 0; o < octaves; ++o)
			{
				sum += amp * ValueNoise2DTileable(x * freq, y * freq, basePeriod * (1 << o), seed + static_cast<uint32_t>(o) * 101u);
				norm += amp;
				amp *= 0.5f;
				freq *= 2.0f;
			}
			return sum / norm; // [0, 1]
		}
	} // namespace

	std::vector<uint8_t> CloudNoiseGenerator::Generate3DNoise(const uint32_t size, JobSystem* jobSystem, const uint32_t seed)
	{
		if (size == 0)
			return {};

		SeededRng rng(seed);

		// Build Perlin octaves for channel R.
		// NYQUIST CONSTRAINT: max lattice period must stay <= size/2 to avoid
		// sampling at exact integer lattice coordinates (where Perlin = 0).
		// For size=32: periods 4/8/16 (3 octaves). Period 32 would alias to zero.
		std::vector<PerlinLattice> perlinOctaves;
		for (int o = 0; o < 3; ++o)
			perlinOctaves.emplace_back(4 << o, rng);

		// Build Worley octaves for channel G (low freq): cells 4/8/16
		std::vector<WorleyLattice> worleyLowOctaves;
		for (int o = 0; o < 3; ++o)
			worleyLowOctaves.emplace_back(4 << o, rng);

		// Build Worley octaves for channel B (high freq): cells 6/12/24.
		// Base 6 (not 8) keeps the highest octave at 24 cells < 32 voxels,
		// staying below Nyquist. Base 8 would hit 32 cells = 1 cell/voxel.
		std::vector<WorleyLattice> worleyHighOctaves;
		for (int o = 0; o < 3; ++o)
			worleyHighOctaves.emplace_back(6 << o, rng);

		// Build Worley for channel A (billow, single octave, 8 cells)
		WorleyLattice worleyBillow(8, rng);

		std::vector<uint8_t> data(static_cast<size_t>(size) * size * size * 4);

		const float invSize = 1.0f / static_cast<float>(size);

		auto generateSlice = [&](const uint32_t z) {
			for (uint32_t y = 0; y < size; ++y)
				for (uint32_t x = 0; x < size; ++x)
				{
					// Sample at voxel CENTERS (x+0.5) to avoid exact integer
					// lattice coordinates where Perlin noise is identically zero.
					const float u = (static_cast<float>(x) + 0.5f) * invSize;
					const float v = (static_cast<float>(y) + 0.5f) * invSize;
					const float w = (static_cast<float>(z) + 0.5f) * invSize;

					// R: Perlin FBM (3 octaves, periods 4/8/16 — Nyquist-safe for size>=32)
					float perlinSum = 0.0f;
					float perlinAmp = 1.0f;
					float perlinNorm = 0.0f;
					for (int o = 0; o < 3; ++o)
					{
						const float freq = static_cast<float>(1 << o);
						perlinSum += perlinAmp * PerlinTileable(perlinOctaves[o], u * freq * 4.0f, v * freq * 4.0f, w * freq * 4.0f);
						perlinNorm += perlinAmp;
						perlinAmp *= 0.5f;
					}
					const float perlin = perlinSum / perlinNorm; // ~[-1, 1]
					const float r = std::clamp(perlin * 0.5f + 0.5f, 0.0f, 1.0f);

					// G: Worley FBM low (3 octaves, cells 4/8/16)
					float worleyLowSum = 0.0f;
					float worleyLowAmp = 1.0f;
					float worleyLowNorm = 0.0f;
					for (int o = 0; o < 3; ++o)
					{
						const float freq = static_cast<float>(1 << o);
						worleyLowSum += worleyLowAmp * WorleyTileable(worleyLowOctaves[o], u * freq * 4.0f, v * freq * 4.0f, w * freq * 4.0f);
						worleyLowNorm += worleyLowAmp;
						worleyLowAmp *= 0.5f;
					}
					const float worleyLow = worleyLowSum / worleyLowNorm;
					const float g = std::clamp(1.0f - worleyLow, 0.0f, 1.0f); // invert: bright cell centers

					// B: Worley FBM high (3 octaves, cells 6/12/24 — below Nyquist)
					float worleyHighSum = 0.0f;
					float worleyHighAmp = 1.0f;
					float worleyHighNorm = 0.0f;
					for (int o = 0; o < 3; ++o)
					{
						const float freq = static_cast<float>(1 << o);
						worleyHighSum += worleyHighAmp * WorleyTileable(worleyHighOctaves[o], u * freq * 6.0f, v * freq * 6.0f, w * freq * 6.0f);
						worleyHighNorm += worleyHighAmp;
						worleyHighAmp *= 0.5f;
					}
					const float worleyHigh = worleyHighSum / worleyHighNorm;
					const float b = std::clamp(1.0f - worleyHigh, 0.0f, 1.0f);

					// A: Worley billow (single octave, 8 cells)
					const float worleyB = WorleyTileable(worleyBillow, u * 8.0f, v * 8.0f, w * 8.0f);
					const float billow = std::clamp(1.0f - std::abs(worleyB * 2.0f - 1.0f), 0.0f, 1.0f);

					const size_t idx = (static_cast<size_t>(z) * size * size +
										static_cast<size_t>(y) * size +
										static_cast<size_t>(x)) *
									   4;
					data[idx + 0] = ToByte(r);
					data[idx + 1] = ToByte(g);
					data[idx + 2] = ToByte(b);
					data[idx + 3] = ToByte(billow);
				}
		};

		if (jobSystem && size > 1u)
			jobSystem->ParallelFor(size, generateSlice);
		else
			for (uint32_t z = 0; z < size; ++z)
				generateSlice(z);

		return data;
	}

	std::vector<uint8_t> CloudNoiseGenerator::GenerateCoverageMap(const uint32_t size, JobSystem* jobSystem, const uint32_t seed)
	{
		if (size == 0)
			return {};

		std::vector<uint8_t> data(static_cast<size_t>(size) * size * 4);

		const uint32_t warpXSeed = HashCombine(seed, 0x1234u);
		const uint32_t warpYSeed = HashCombine(seed, 0x5678u);
		const uint32_t coverageSeed = HashCombine(seed, 0xABCDEFu);
		const uint32_t cloudTypeSeed = HashCombine(seed, 0xF00Du);
		const uint32_t erosionSeed = HashCombine(seed, 0xBEEFu);

		const float invSize = 1.0f / static_cast<float>(size);

		auto generateRow = [&](const uint32_t y) {
			for (uint32_t x = 0; x < size; ++x)
			{
				const float u = static_cast<float>(x) * invSize;
				const float v = static_cast<float>(y) * invSize;

				// R: coverage FBM — base period 4, 5 octaves (large weather systems
				// down to medium detail). Domain-warped for more natural patterns.
				const float warpX = ValueFbm2DTileable(u * 4.0f + 11.3f, v * 4.0f + 7.7f, 4, 3, warpXSeed) - 0.5f;
				const float warpY = ValueFbm2DTileable(u * 4.0f + 3.1f, v * 4.0f + 19.2f, 4, 3, warpYSeed) - 0.5f;
				const float coverage = ValueFbm2DTileable(u * 4.0f + warpX * 1.5f, v * 4.0f + warpY * 1.5f, 4, 5, coverageSeed);

				// G: cloud type / height-gradient bias — low-frequency gradient that
				// biases cumulus (high G) vs stratus (low G) regions.
				const float cloudType = ValueFbm2DTileable(u * 2.0f + 31.4f, v * 2.0f + 17.9f, 2, 3, cloudTypeSeed);

				// B: detail erosion bias — medium-frequency noise that modulates
				// how aggressively edges erode in each region.
				const float erosionBias = ValueFbm2DTileable(u * 8.0f + 5.5f, v * 8.0f + 43.1f, 8, 3, erosionSeed);

				const size_t idx = (static_cast<size_t>(y) * size + static_cast<size_t>(x)) * 4;
				data[idx + 0] = ToByte(std::clamp(coverage, 0.0f, 1.0f));
				data[idx + 1] = ToByte(std::clamp(cloudType, 0.0f, 1.0f));
				data[idx + 2] = ToByte(std::clamp(erosionBias, 0.0f, 1.0f));
				data[idx + 3] = 255u;
			}
		};

		if (jobSystem && size > 1u)
			jobSystem->ParallelFor(size, generateRow);
		else
			for (uint32_t y = 0; y < size; ++y)
				generateRow(y);

		return data;
	}
} // namespace BetterThanNothing

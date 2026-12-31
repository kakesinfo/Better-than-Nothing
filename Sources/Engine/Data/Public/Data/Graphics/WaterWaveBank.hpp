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

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace BetterThanNothing::WaterWaves
{
	struct Wave
	{
		float directionX;
		float directionZ;
		float steepness;
		float wavelength;
		float phase;
	};

#define WATER_WAVE_FIRST(...) {__VA_ARGS__}
#define WATER_WAVE_NEXT(...) ,{__VA_ARGS__}
	inline constexpr std::array<Wave, 12> kWaves{{
#include "WaterWaveTable.inc"
	}};
#undef WATER_WAVE_FIRST
#undef WATER_WAVE_NEXT

	enum class Lod
	{
		All,
		Macro,
		Micro,
	};

	[[nodiscard]] inline constexpr float Pi() noexcept { return 3.14159265359f; }

	[[nodiscard]] inline float Smoothstep(const float edge0, const float edge1, const float x) noexcept
	{
		const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	[[nodiscard]] inline constexpr bool IsMacro(const Wave& wave) noexcept
	{
		return wave.wavelength >= 4.0f;
	}

	[[nodiscard]] inline float MicroFade(const Wave& wave, const float viewDist) noexcept
	{
		if (IsMacro(wave))
			return 1.0f;
		return 1.0f - Smoothstep(10.0f * wave.wavelength, 26.0f * wave.wavelength, std::max(viewDist, 0.0f));
	}

	[[nodiscard]] inline float PhaseSpeed(const float k, const float depth) noexcept
	{
		const float h = std::max(depth, 0.05f);
		return std::sqrt((9.81f / k) * std::tanh(k * h));
	}

	[[nodiscard]] inline float ShoalingScale(const float depth, const float waveScale) noexcept
	{
		const float h = std::max(depth, 0.0f);
		const float shoreFade = Smoothstep(0.03f, 0.35f, h);
		const float shoal = 1.0f + 0.85f * (1.0f - Smoothstep(0.35f, 2.2f, h));
		return std::max(waveScale, 0.0f) * shoreFade * shoal;
	}

	[[nodiscard]] inline float BreakingFactor(const float depth, const float ampScale) noexcept
	{
		const float steepness = 0.27f * std::max(ampScale, 0.0f);
		const float breaking = Smoothstep(0.35f, 0.70f, steepness) * (1.0f - Smoothstep(0.60f, 2.40f, std::max(depth, 0.0f)));
		// The former Iribarren/plunging term was always zero whenever breaking
		// was nonzero. Keep the effective model explicit without changing output.
		return std::clamp(breaking * 0.65f, 0.0f, 1.0f);
	}

	[[nodiscard]] inline float LimitedSteepness(const float baseSteepness, const float depth, const float ampScale) noexcept
	{
		return baseSteepness * (1.0f - 0.45f * BreakingFactor(depth, ampScale));
	}

	[[nodiscard]] inline float AmplitudeModulation(const Wave& wave, const float x, const float z, const float t) noexcept
	{
		return 1.0f
			+ 0.10f * std::sin(t * 0.031f + wave.phase * 1.7f + x * 0.019f - z * 0.013f)
			+ 0.05f * std::sin(t * 0.053f + wave.phase * 2.3f);
	}

	[[nodiscard]] inline float Steepness(const Wave& wave, const float x, const float z, const float t,
		const float ampScale, const float depth, const float lodFade) noexcept
	{
		return LimitedSteepness(wave.steepness * ampScale * lodFade * AmplitudeModulation(wave, x, z, t), depth, ampScale);
	}

	// Normalized steepness-weighted mean direction of kWaves (WaterWaveTable.inc).
	// Rotating from this vector to the global wind direction aligns the dominant
	// wave train while preserving the seeded angular spread.
	inline constexpr float kDefaultDominantDirectionX = 0.715593406f;
	inline constexpr float kDefaultDominantDirectionZ = 0.698517056f;

	inline void RotateWaveDirection(
		const float dirX,
		const float dirZ,
		const float windDirX,
		const float windDirZ,
		float&		outX,
		float&		outZ) noexcept
	{
		const float lenSq = windDirX * windDirX + windDirZ * windDirZ;
		if (lenSq <= 1e-8f)
		{
			outX = dirX;
			outZ = dirZ;
			return;
		}
		const float invLen = 1.0f / std::sqrt(lenSq);
		const float wx = windDirX * invLen;
		const float wz = windDirZ * invLen;
		// 2D rotation mapping kDefaultDominantDirection -> (wx, wz).
		const float cosA = kDefaultDominantDirectionX * wx + kDefaultDominantDirectionZ * wz;
		const float sinA = kDefaultDominantDirectionX * wz - kDefaultDominantDirectionZ * wx;
		outX = dirX * cosA - dirZ * sinA;
		outZ = dirX * sinA + dirZ * cosA;
	}

	[[nodiscard]] inline float Phase(
		const Wave& wave,
		const float x,
		const float z,
		const float t,
		const float depth,
		const float windDirX = kDefaultDominantDirectionX,
		const float windDirZ = kDefaultDominantDirectionZ) noexcept
	{
		(void)depth;
		const float k = 2.0f * Pi() / wave.wavelength;
		// Keep angular frequency independent of local depth so sloped beds cannot
		// accumulate a secular phase gradient k * t * c'(h) * grad(h) over time.
		const float omega = std::sqrt(9.81f * k);
		const float a = x * 0.083f + z * 0.061f;
		const float b = -x * 0.047f + z * 0.097f;
		const float warpX = 0.18f * (std::sin(a + t * 0.037f) + 0.45f * std::sin(b - t * 0.059f));
		const float warpZ = 0.18f * (std::cos(b + t * 0.043f) + 0.45f * std::cos(a - t * 0.071f));
		const float phaseModulation = 0.18f * std::sin(t * 0.041f + wave.phase * 1.3f)
			+ 0.09f * std::sin(t * 0.067f + wave.phase * 2.1f);
		float dirX = wave.directionX;
		float dirZ = wave.directionZ;
		RotateWaveDirection(wave.directionX, wave.directionZ, windDirX, windDirZ, dirX, dirZ);
		return k * (dirX * (x + warpX) + dirZ * (z + warpZ)) - omega * t + wave.phase + phaseModulation;
	}

	struct Displacement2D
	{
		float x = 0.0f;
		float z = 0.0f;
	};

	// Horizontal Gerstner displacement in the same base-XZ parameterization as
	// Shaders/water/wave_common.glsl. Used to invert mesh displacement for CPU
	// camera coverage instead of treating world XZ as undisplaced mesh XZ.
	[[nodiscard]] inline Displacement2D HorizontalDisplacement(const float x, const float z, const float t, const float ampScale,
		const float depth, const Lod lod = Lod::All, const float viewDist = 0.0f,
		const float windDirX = kDefaultDominantDirectionX, const float windDirZ = kDefaultDominantDirectionZ) noexcept
	{
		Displacement2D result{};
		for (const Wave& wave : kWaves)
		{
			const bool macro = IsMacro(wave);
			if ((lod == Lod::Macro && !macro) || (lod == Lod::Micro && macro))
				continue;
			const float lodFade = MicroFade(wave, viewDist);
			const float steepness = Steepness(wave, x, z, t, ampScale, depth, lodFade);
			const float k = 2.0f * Pi() / wave.wavelength;
			const float amplitude = steepness / k;
			const float cosPhase = std::cos(Phase(wave, x, z, t, depth, windDirX, windDirZ));
			float		dirX = wave.directionX;
			float		dirZ = wave.directionZ;
			RotateWaveDirection(wave.directionX, wave.directionZ, windDirX, windDirZ, dirX, dirZ);
			result.x += dirX * amplitude * cosPhase;
			result.z += dirZ * amplitude * cosPhase;
		}
		return result;
	}

	[[nodiscard]] inline float Height(const float x, const float z, const float t, const float ampScale,
		const float depth, const Lod lod = Lod::All, const float viewDist = 0.0f,
		const float windDirX = kDefaultDominantDirectionX, const float windDirZ = kDefaultDominantDirectionZ) noexcept
	{
		float height = 0.0f;
		for (const Wave& wave : kWaves)
		{
			const bool macro = IsMacro(wave);
			if ((lod == Lod::Macro && !macro) || (lod == Lod::Micro && macro))
				continue;
			const float lodFade = MicroFade(wave, viewDist);
			const float steepness = Steepness(wave, x, z, t, ampScale, depth, lodFade);
			const float k = 2.0f * Pi() / wave.wavelength;
			height += (steepness / k) * std::sin(Phase(wave, x, z, t, depth, windDirX, windDirZ));
		}
		return height;
	}
}

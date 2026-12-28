/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#include <Renderer/WaterCoverage.hpp>

#include <Data/Graphics/WaterViewData.hpp>
#include <Data/Graphics/WaterWaveBank.hpp>
#include <algorithm>
#include <cmath>

namespace BetterThanNothing
{
	namespace
	{
		[[nodiscard]] float QuinticSmoothstep(const float t) noexcept
		{
			const float c = std::clamp(t, 0.0f, 1.0f);
			return c * c * c * (c * (c * 6.0f - 15.0f) + 10.0f);
		}

		[[nodiscard]] float BodyFootprint(const WaterBodyDescriptor& body, const float x, const float z) noexcept
		{
			const float dx = (x - body.centerX) / std::max(body.radiusX, 1e-3f);
			const float dz = (z - body.centerZ) / std::max(body.radiusZ, 1e-3f);
			const float normDist = std::sqrt(dx * dx + dz * dz);
			const float outerRadius = std::max(body.outerRadius, 1.001f);
			return QuinticSmoothstep(1.0f - std::clamp((normDist - 1.0f) / (outerRadius - 1.0f), 0.0f, 1.0f));
		}
	}

	WaterCameraEvaluation EvaluateWaterCameraCoverage(
		const Vector3& cameraPosition,
		const float time,
		const float waterLevel,
		const float waveScale,
		const float submersionBlendWidth,
		const WaterSystemComponent* waterSystem) noexcept
	{
		WaterCameraEvaluation result{};
		result.surfaceY = waterLevel;
		const float x = cameraPosition.GetX();
		const float z = cameraPosition.GetZ();
		const float blendWidth = std::max(submersionBlendWidth, 0.001f);
		const bool hasBodies = waterSystem != nullptr && !waterSystem->bodies.empty();
		const bool hasHeightSampler = waterSystem != nullptr && static_cast<bool>(waterSystem->sampleHeight);
		const float terrainHeight = hasHeightSampler ? waterSystem->sampleHeight(x, z) : waterLevel - 4.0f;

		if (hasBodies)
		{
			float bestSecondary = -1.0f;
			result.coverage = -1.0f;
			for (std::size_t i = 0; i < waterSystem->bodies.size() && i < MAX_WATER_BODIES; ++i)
			{
				const WaterBodyDescriptor& body = waterSystem->bodies[i];
				const float footprint = BodyFootprint(body, x, z);
				const float staticDepth = std::max(body.waterLevel - terrainHeight, 0.0f);
				const float depthFade = WaterWaves::Smoothstep(0.0f, 0.15f, staticDepth);
				const float secondary = footprint * depthFade;
				const float ampScale = WaterWaves::ShoalingScale(staticDepth, waveScale);
				const float surfaceY = body.waterLevel + WaterWaves::Height(x, z, time, ampScale, staticDepth, WaterWaves::Lod::Macro);
				const float coverage = secondary * WaterWaves::Smoothstep(-0.5f * blendWidth, 0.5f * blendWidth, surfaceY - cameraPosition.GetY());
				if (coverage > result.coverage + 1e-6f || (std::abs(coverage - result.coverage) <= 1e-6f && secondary > bestSecondary))
				{
					result.coverage = coverage;
					result.bodyIndex = static_cast<int32_t>(i);
					result.staticDepth = staticDepth;
					result.surfaceY = surfaceY;
					bestSecondary = secondary;
				}
			}
			result.coverage = std::clamp(result.coverage, 0.0f, 1.0f);
			return result;
		}

		// No authored bodies: preserve the previous infinite-plane fallback, but
		// make its transition wave-aware instead of a hard camera-Y switch.
		result.bodyIndex = -1;
		result.staticDepth = std::max(waterLevel - terrainHeight, 0.0f);
		const float ampScale = WaterWaves::ShoalingScale(result.staticDepth, waveScale);
		result.surfaceY = waterLevel + WaterWaves::Height(x, z, time, ampScale, result.staticDepth, WaterWaves::Lod::Macro);
		const float depthFade = hasHeightSampler ? WaterWaves::Smoothstep(0.0f, 0.15f, result.staticDepth) : 1.0f;
		result.coverage = depthFade * WaterWaves::Smoothstep(-0.5f * blendWidth, 0.5f * blendWidth, result.surfaceY - cameraPosition.GetY());
		return result;
	}
}

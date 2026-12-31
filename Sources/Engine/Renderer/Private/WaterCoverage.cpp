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
#include <limits>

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

		struct WaveInverseResult
		{
			float x = 0.0f;
			float z = 0.0f;
			float residual = 0.0f;
		};

		template <typename DepthSampler>
		[[nodiscard]] WaveInverseResult InvertWaveXZ(
			const float worldX, const float worldZ, const float time, const float waveScale,
			const float windDirX, const float windDirZ,
			DepthSampler&& sampleDepth) noexcept
		{
			struct Residual
			{
				float x;
				float z;
				float length;
			};
			auto evaluate = [&](const float x, const float z) {
				const float depth = std::max(sampleDepth(x, z), 0.0f);
				const float ampScale = WaterWaves::ShoalingScale(depth, waveScale);
				const WaterWaves::Displacement2D offset = WaterWaves::HorizontalDisplacement(
					x, z, time, ampScale, depth, WaterWaves::Lod::Macro, 0.0f, windDirX, windDirZ);
				const float residualX = x + offset.x - worldX;
				const float residualZ = z + offset.z - worldZ;
				return Residual{residualX, residualZ, std::hypot(residualX, residualZ)};
			};

			float x = worldX;
			float z = worldZ;
			float bestX = x;
			float bestZ = z;
			float bestResidual = std::numeric_limits<float>::max();
			auto consider = [&](const float candidateX, const float candidateZ, const Residual& residual) {
				if (residual.length < bestResidual)
				{
					bestResidual = residual.length;
					bestX = candidateX;
					bestZ = candidateZ;
				}
			};

			// Newton solve of world = base + offset(base), with a numerical
			// Jacobian and line search. Every iterate is residual-checked.
			for (int iteration = 0; iteration < 10 && bestResidual > 0.0005f; ++iteration)
			{
				const Residual current = evaluate(x, z);
				consider(x, z, current);
				if (bestResidual <= 0.0005f)
					break;
				constexpr float epsilon = 0.05f;
				const Residual nextX = evaluate(x + epsilon, z);
				const Residual nextZ = evaluate(x, z + epsilon);
				// evaluate() is base + offset - world, so these finite differences
				// already include the identity derivative on the diagonal.
				const float j00 = (nextX.x - current.x) / epsilon;
				const float j10 = (nextX.z - current.z) / epsilon;
				const float j01 = (nextZ.x - current.x) / epsilon;
				const float j11 = (nextZ.z - current.z) / epsilon;
				const float determinant = j00 * j11 - j01 * j10;
				if (std::abs(determinant) <= 1e-5f)
					break;
				const float deltaX = (-j11 * current.x + j01 * current.z) / determinant;
				const float deltaZ = (j10 * current.x - j00 * current.z) / determinant;

				bool accepted = false;
				float step = 1.0f;
				for (int lineSearch = 0; lineSearch < 8; ++lineSearch)
				{
					const float candidateX = x + step * deltaX;
					const float candidateZ = z + step * deltaZ;
					const Residual candidate = evaluate(candidateX, candidateZ);
					consider(candidateX, candidateZ, candidate);
					if (candidate.length < current.length)
					{
						x = candidateX;
						z = candidateZ;
						accepted = true;
						break;
					}
					step *= 0.5f;
				}
				if (!accepted)
					break;
			}

			// Damped fixed-point fallback from the best Newton iterate.
			x = bestX;
			z = bestZ;
			for (int iteration = 0; iteration < 12 && bestResidual > 0.0005f; ++iteration)
			{
				const Residual current = evaluate(x, z);
				consider(x, z, current);
				if (bestResidual <= 0.0005f)
					break;
				constexpr float damping = 0.15f;
				x -= damping * current.x;
				z -= damping * current.z;
			}

			// Always retain the lowest-residual iterate. Falling back to identity
			// above an arbitrary threshold can discard a substantially better
			// base point and make the reported residual discontinuous.
			return {bestX, bestZ, bestResidual};
		}
	}

	WaterCameraEvaluation EvaluateWaterCameraCoverage(
		const Vector3& cameraPosition,
		const float time,
		const float waterLevel,
		const float waveScale,
		const float submersionBlendWidth,
		const WaterSystemComponent* waterSystem,
		const float windDirX,
		const float windDirZ) noexcept
	{
		WaterCameraEvaluation result{};
		result.surfaceY = waterLevel;
		const float worldX = cameraPosition.GetX();
		const float worldZ = cameraPosition.GetZ();
		float x = worldX;
		float z = worldZ;
		const float blendWidth = std::max(submersionBlendWidth, 0.001f);
		const bool hasWaterSystem = waterSystem != nullptr;
		const bool hasRenderedDepthSampler = hasWaterSystem && static_cast<bool>(waterSystem->sampleWaterDepth);
		const bool hasHeightSampler = hasWaterSystem && static_cast<bool>(waterSystem->sampleHeight);
		const bool hasTerrainSampler = hasRenderedDepthSampler || hasHeightSampler;

		auto sampleTerrain = [&](const float sampleX, const float sampleZ, float& height) {
			if (hasRenderedDepthSampler)
			{
				// Exact corner-clamped, triangle-interpolated depth used by the GPU
				// water mesh, preferred over analytic height at the same base XZ.
				const float depth = std::max(waterSystem->sampleWaterDepth(sampleX, sampleZ), 0.0f);
				height = waterLevel - depth;
				return depth;
			}
			if (hasHeightSampler)
			{
				height = waterSystem->sampleHeight(sampleX, sampleZ);
				return std::max(waterLevel - height, 0.0f);
			}
			if (!hasWaterSystem)
			{
				// Legacy infinite-plane fallback only when no water system exists.
				height = waterLevel - 4.0f;
				return 4.0f;
			}
			// A present system without samplers must not invent a global ocean.
			height = waterLevel;
			return 0.0f;
		};

		// Invert worldXZ = baseXZ + horizontalGerstner(baseXZ) for the shared
		// global-level water mesh, retaining the lowest-residual iterate.
		float inversionResidual = 0.0f;
		if (waveScale > 0.0f && (hasTerrainSampler || !hasWaterSystem))
		{
			const WaveInverseResult inverse = InvertWaveXZ(worldX, worldZ, time, waveScale, windDirX, windDirZ,
				[&](const float sampleX, const float sampleZ) {
					float height = waterLevel;
					return sampleTerrain(sampleX, sampleZ, height);
				});
			x = inverse.x;
			z = inverse.z;
			inversionResidual = inverse.residual;
		}

		float terrainHeight = waterLevel;
		const float renderedDepth = sampleTerrain(x, z, terrainHeight);

		// Natural terrain depressions remain water even outside the authored
		// ellipses. The fallback is suppressed smoothly inside an authored body
		// below, rather than being discarded everywhere a body list exists.
		result.bodyIndex = -1;
		result.baseX = x;
		result.baseZ = z;
		result.inversionResidual = inversionResidual;
		result.staticDepth = renderedDepth;
		const float fallbackDepthFade = WaterWaves::Smoothstep(0.0f, 0.15f, result.staticDepth);
		const float fallbackAmpScale = WaterWaves::ShoalingScale(result.staticDepth, waveScale);
		result.surfaceY = waterLevel + WaterWaves::Height(x, z, time, fallbackAmpScale, result.staticDepth, WaterWaves::Lod::Macro, 0.0f, windDirX, windDirZ);
		const float fallbackSubmersion = WaterWaves::Smoothstep(-0.5f * blendWidth, 0.5f * blendWidth,
			result.surfaceY - cameraPosition.GetY());
		const float fallbackCoverage = fallbackDepthFade * fallbackSubmersion;

		float maxFootprint = 0.0f;
		float bestBodyCoverage = 0.0f;
		float bestBodySecondary = -1.0f;
		WaterCameraEvaluation bestBody{};
		bestBody.bodyIndex = -1;
		bestBody.surfaceY = waterLevel;
		bestBody.baseX = x;
		bestBody.baseZ = z;
		bestBody.inversionResidual = inversionResidual;
		if (waterSystem != nullptr)
		{
			for (std::size_t i = 0; i < waterSystem->bodies.size() && i < MAX_WATER_BODIES; ++i)
			{
				const WaterBodyDescriptor& body = waterSystem->bodies[i];
				// Without a terrain sampler, authored depth is the only safe local
				// information. Do not replace it with an invented 4m global bed.
				const float staticDepth = hasTerrainSampler
					? std::max(body.waterLevel - terrainHeight, 0.0f)
					: std::max(body.depth, 0.0f);
				float bodyX = x;
				float bodyZ = z;
				float bodyResidual = inversionResidual;
				if (!hasTerrainSampler && waveScale > 0.0f)
				{
					const WaveInverseResult inverse = InvertWaveXZ(worldX, worldZ, time, waveScale, windDirX, windDirZ,
						[&](float, float) { return staticDepth; });
					bodyX = inverse.x;
					bodyZ = inverse.z;
					bodyResidual = inverse.residual;
				}
				const float footprint = BodyFootprint(body, bodyX, bodyZ);
				if (staticDepth > 0.0f)
					maxFootprint = std::max(maxFootprint, footprint);
				const float depthFade = WaterWaves::Smoothstep(0.0f, 0.15f, staticDepth);
				const float secondary = footprint * depthFade;
				if (secondary <= 0.0f)
					continue;
				const float ampScale = WaterWaves::ShoalingScale(staticDepth, waveScale);
				const float surfaceY = body.waterLevel + WaterWaves::Height(bodyX, bodyZ, time, ampScale, staticDepth, WaterWaves::Lod::Macro, 0.0f, windDirX, windDirZ);
				const float submersion = WaterWaves::Smoothstep(-0.5f * blendWidth, 0.5f * blendWidth,
					surfaceY - cameraPosition.GetY());
				const float coverage = secondary * submersion;
				if (coverage > bestBodyCoverage + 1e-6f ||
					(std::abs(coverage - bestBodyCoverage) <= 1e-6f && secondary > bestBodySecondary))
				{
					bestBodyCoverage = coverage;
					bestBodySecondary = secondary;
					bestBody.bodyIndex = static_cast<int32_t>(i);
					bestBody.staticDepth = staticDepth;
					bestBody.surfaceY = surfaceY;
					bestBody.baseX = bodyX;
					bestBody.baseZ = bodyZ;
					bestBody.inversionResidual = bodyResidual;
				}
			}
		}

		// Union of the authored-body and natural-terrain contributions. With one
		// body at the same level this is continuous at every ellipse boundary:
		// footprint * depth + (1 - footprint) * depth == depth. maxFootprint is
		// continuous even when the dominant local-level body changes at a crossover.
		const float fallbackContribution = fallbackCoverage * (1.0f - maxFootprint);
		result.coverage = std::clamp(bestBodyCoverage + fallbackContribution, 0.0f, 1.0f);
		if (bestBody.bodyIndex >= 0 && bestBodyCoverage >= fallbackContribution)
		{
			result.bodyIndex = bestBody.bodyIndex;
			result.staticDepth = bestBody.staticDepth;
			result.surfaceY = bestBody.surfaceY;
			result.baseX = bestBody.baseX;
			result.baseZ = bestBody.baseZ;
			result.inversionResidual = bestBody.inversionResidual;
		}
		return result;
	}
}

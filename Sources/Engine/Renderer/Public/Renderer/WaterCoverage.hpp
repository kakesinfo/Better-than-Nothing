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

#include <Data/Graphics/WaterWaveBank.hpp>
#include <Math/Vector3.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <cstdint>

namespace BetterThanNothing
{
	struct WaterCameraEvaluation
	{
		float coverage = 0.0f;
		int32_t bodyIndex = -1;
		float staticDepth = 0.0f;
		float surfaceY = 0.0f;
		// Undisplaced mesh XZ and forward residual used to validate the
		// world-to-base Gerstner inversion (not uploaded to the GPU).
		float baseX = 0.0f;
		float baseZ = 0.0f;
		float inversionResidual = 0.0f;
	};

	[[nodiscard]] WaterCameraEvaluation EvaluateWaterCameraCoverage(
		const Vector3& cameraPosition,
		float time,
		float waterLevel,
		float waveScale,
		float submersionBlendWidth,
		const WaterSystemComponent* waterSystem,
		float windDirX = WaterWaves::kDefaultDominantDirectionX,
		float windDirZ = WaterWaves::kDefaultDominantDirectionZ) noexcept;
}

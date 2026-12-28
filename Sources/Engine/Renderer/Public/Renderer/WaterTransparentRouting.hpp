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

#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <cmath>

namespace BetterThanNothing
{
	struct WaterBoundsY
	{
		float min = 0.0f;
		float max = 0.0f;
	};

	[[nodiscard]] inline WaterBoundsY ComputeWorldBoundsY(
		const Vector3& localMin, const Vector3& localMax, const Matrix4& worldMatrix) noexcept
	{
		const Vector3 localCenter = (localMin + localMax) * 0.5f;
		const Vector3 localExtents = (localMax - localMin) * 0.5f;
		const Vector3 worldCenter = worldMatrix.TransformPoint(localCenter);
		const Vector4 col0 = worldMatrix.GetColumn(0);
		const Vector4 col1 = worldMatrix.GetColumn(1);
		const Vector4 col2 = worldMatrix.GetColumn(2);
		const Vector3 right(std::fabs(col0.GetX()), std::fabs(col0.GetY()), std::fabs(col0.GetZ()));
		const Vector3 up(std::fabs(col1.GetX()), std::fabs(col1.GetY()), std::fabs(col1.GetZ()));
		const Vector3 forward(std::fabs(col2.GetX()), std::fabs(col2.GetY()), std::fabs(col2.GetZ()));
		const Vector3 worldExtents = right * localExtents.GetX() + up * localExtents.GetY() + forward * localExtents.GetZ();
		return {worldCenter.GetY() - worldExtents.GetY(), worldCenter.GetY() + worldExtents.GetY()};
	}

	// Conservative Doom-style object routing. Fully opposite-side geometry is
	// rendered before water; same-side geometry and plane straddlers stay after
	// water, so every packet is emitted exactly once without double blending.
	[[nodiscard]] inline constexpr bool ShouldRenderTransparentBeforeWater(
		const WaterBoundsY bounds, const bool cameraAboveWater, const float waterLevel) noexcept
	{
		return cameraAboveWater ? bounds.max < waterLevel : bounds.min > waterLevel;
	}

	// Fullscreen underwater composite mirrored by water_underwater_composite.frag.
	// aboveImage is the current HDR destination D; the below target stores the
	// nearest valid underwater color and local alpha, completed over background B.
	[[nodiscard]] inline constexpr float CompositeWaterBelowTargetChannel(
		const float background, const float below, const float belowAlpha,
		const float aboveImage, const float cameraCoverage) noexcept
	{
		const float belowImage = belowAlpha * below + (1.0f - belowAlpha) * background;
		return cameraCoverage * belowImage + (1.0f - cameraCoverage) * aboveImage;
	}

	// One color channel of the complete-image water crossfade mirrored by
	// water.frag and the two-stage underwater pass. A/a are the above image/alpha,
	// U/d the below image/alpha, B the shared pre-water background and c the
	// continuous camera coverage. Each image is completed over B before the
	// camera crossfade, so fractional shoreline/occlusion alpha cannot leak B.
	[[nodiscard]] inline constexpr float CompositeWaterImagesChannel(
		const float background, const float above, const float below,
		const float aboveAlpha, const float belowAlpha, const float cameraCoverage) noexcept
	{
		const float aboveImage = aboveAlpha * above + (1.0f - aboveAlpha) * background;
		return CompositeWaterBelowTargetChannel(background, below, belowAlpha, aboveImage, cameraCoverage);
	}
}

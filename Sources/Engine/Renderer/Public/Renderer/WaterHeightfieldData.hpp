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
#include <Math/Vector2.hpp>
#include <Math/Vector4.hpp>
#include <cstddef>
#include <cstdint>

namespace BetterThanNothing
{
	// std140 layout shared with Shaders/water/heightfield_overlay.vert.
	// grid = originX, originZ, cellSize, verticesPerSide.
	// water = waterLevel, elapsedTime, enabled, pointerActive.
	struct WaterHeightfieldData
	{
		alignas(16) Matrix4 viewProj = Matrix4::Identity;
		alignas(16) Vector4 grid = Vector4(0.0f, 0.0f, 0.0f, 0.0f);
		alignas(16) Vector4 water = Vector4(0.0f, 0.0f, 0.0f, 0.0f);
	};

	static_assert(sizeof(WaterHeightfieldData) == 96);
	static_assert(offsetof(WaterHeightfieldData, viewProj) == 0);
	static_assert(offsetof(WaterHeightfieldData, grid) == 64);
	static_assert(offsetof(WaterHeightfieldData, water) == 80);

	[[nodiscard]] Vector2 WaterHeightfieldMouseToNdc(float mouseX, float mouseY, uint32_t width, uint32_t height) noexcept;
	[[nodiscard]] Vector2 WaterHeightfieldMouseToNdc(float mouseX, float mouseY,
		uint32_t logicalWidth, uint32_t logicalHeight, uint32_t physicalWidth, uint32_t physicalHeight) noexcept;
	[[nodiscard]] bool TryIntersectWaterHeightfieldPlane(const Matrix4& inverseViewProj, const Vector2& ndc,
		float waterLevel, Vector2& outWorldXZ) noexcept;
	[[nodiscard]] bool WaterHeightfieldGridContains(const Vector2& origin, float cellSize, int cells,
		const Vector2& worldXZ) noexcept;
}

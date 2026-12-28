/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#include <Renderer/WaterHeightfieldData.hpp>

#include <cmath>

namespace BetterThanNothing
{
	Vector2 WaterHeightfieldMouseToNdc(const float mouseX, const float mouseY, const uint32_t width, const uint32_t height) noexcept
	{
		return WaterHeightfieldMouseToNdc(mouseX, mouseY, width, height, width, height);
	}

	Vector2 WaterHeightfieldMouseToNdc(const float mouseX, const float mouseY,
		const uint32_t logicalWidth, const uint32_t logicalHeight,
		const uint32_t physicalWidth, const uint32_t physicalHeight) noexcept
	{
		// SDL mouse events are logical-window coordinates even when the
		// swapchain extent is larger on HiDPI. Fall back to physical dimensions
		// only when no valid logical size has been published yet.
		const uint32_t width = logicalWidth != 0u ? logicalWidth : physicalWidth;
		const uint32_t height = logicalHeight != 0u ? logicalHeight : physicalHeight;
		if (width == 0u || height == 0u)
			return Vector2::Zero;
		// The engine flips projection Y and uses a positive-height Vulkan
		// viewport, so top-left window coordinates map to NDC (-1, -1).
		return Vector2(2.0f * mouseX / static_cast<float>(width) - 1.0f,
			2.0f * mouseY / static_cast<float>(height) - 1.0f);
	}

	bool TryIntersectWaterHeightfieldPlane(const Matrix4& inverseViewProj, const Vector2& ndc,
		const float waterLevel, Vector2& outWorldXZ) noexcept
	{
		if (!std::isfinite(ndc.GetX()) || !std::isfinite(ndc.GetY()) || !std::isfinite(waterLevel) ||
			ndc.GetX() < -1.0f || ndc.GetX() > 1.0f || ndc.GetY() < -1.0f || ndc.GetY() > 1.0f)
			return false;

		auto unproject = [&](const float z, Vector3& outPoint) {
			const Vector4 clip = inverseViewProj * Vector4(ndc.GetX(), ndc.GetY(), z, 1.0f);
			if (std::abs(clip.GetW()) <= 1e-6f)
				return false;
			const Vector4 point = clip / clip.GetW();
			outPoint = Vector3(point.GetX(), point.GetY(), point.GetZ());
			return std::isfinite(outPoint.GetX()) && std::isfinite(outPoint.GetY()) && std::isfinite(outPoint.GetZ());
		};

		Vector3 nearPoint{};
		Vector3 farPoint{};
		if (!unproject(0.0f, nearPoint) || !unproject(1.0f, farPoint))
			return false;

		const Vector3 direction = farPoint - nearPoint;
		if (std::abs(direction.GetY()) <= 1e-6f)
			return false;
		const float distance = (waterLevel - nearPoint.GetY()) / direction.GetY();
		if (!std::isfinite(distance) || distance < 0.0f || distance > 1.0f)
			return false;

		const Vector3 hit = nearPoint + direction * distance;
		outWorldXZ = Vector2(hit.GetX(), hit.GetZ());
		return std::isfinite(outWorldXZ.GetX()) && std::isfinite(outWorldXZ.GetY());
	}

	bool WaterHeightfieldGridContains(const Vector2& origin, const float cellSize, const int cells,
		const Vector2& worldXZ) noexcept
	{
		if (cellSize <= 0.0f || cells <= 0 || !std::isfinite(worldXZ.GetX()) || !std::isfinite(worldXZ.GetY()))
			return false;
		const float extent = cellSize * static_cast<float>(cells);
		return worldXZ.GetX() >= origin.GetX() && worldXZ.GetX() <= origin.GetX() + extent &&
			worldXZ.GetY() >= origin.GetY() && worldXZ.GetY() <= origin.GetY() + extent;
	}
}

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

#include <Math/Vector2.hpp>
#include <array>
#include <cstddef>

namespace BetterThanNothing
{
	// Small camera-centered interactive heightfield. Reprojection is an exact
	// integer cell copy (no bilinear diffusion), followed by fixed-step wave
	// integration. This is a visual prototype, not a physics/collision system.
	class WaterHeightfieldSimulation
	{
	public:
		static constexpr int kCells = 128;
		static constexpr int kVerticesPerSide = kCells + 1;
		static constexpr std::size_t kValueCount = static_cast<std::size_t>(kVerticesPerSide) * kVerticesPerSide;
		static constexpr float kFixedDeltaTime = 1.0f / 60.0f;

		void Reset(const Vector2& cameraXZ, float cellSize = 0.5f) noexcept;
		void Reproject(const Vector2& cameraXZ) noexcept;
		void Step(float deltaTime) noexcept;
		void ApplyImpulse(const Vector2& worldXZ, float strength) noexcept;

		[[nodiscard]] bool IsInitialized() const noexcept { return m_initialized; }
		[[nodiscard]] Vector2 GetOrigin() const noexcept { return Vector2(m_originX, m_originZ); }
		[[nodiscard]] float GetCellSize() const noexcept { return m_cellSize; }
		[[nodiscard]] float GetWaveSpeed() const noexcept { return m_waveSpeed; }
		[[nodiscard]] float GetAccumulator() const noexcept { return m_accumulator; }
		[[nodiscard]] const std::array<float, kValueCount>& GetHeights() const noexcept { return m_heights; }
		[[nodiscard]] const std::array<float, kValueCount>& GetVelocities() const noexcept { return m_velocities; }

	private:
		void Substep() noexcept;

		bool m_initialized = false;
		int m_centerCellX = 0;
		int m_centerCellZ = 0;
		float m_originX = 0.0f;
		float m_originZ = 0.0f;
		float m_cellSize = 0.5f;
		float m_waveSpeed = 2.0f;
		float m_accumulator = 0.0f;
		std::array<float, kValueCount> m_heights{};
		std::array<float, kValueCount> m_velocities{};
		std::array<float, kValueCount> m_scratchHeights{};
		std::array<float, kValueCount> m_scratchVelocities{};
	};
}

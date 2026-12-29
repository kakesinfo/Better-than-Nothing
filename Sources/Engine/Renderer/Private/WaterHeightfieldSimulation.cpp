/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#include <Renderer/WaterHeightfieldSimulation.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace BetterThanNothing
{
	namespace
	{
		[[nodiscard]] inline bool CellCenter(const float coordinate, const float cellSize, int& center) noexcept
		{
			if (!std::isfinite(coordinate) || !std::isfinite(cellSize) || cellSize <= 0.0f)
				return false;
			const double scaled = std::floor(static_cast<double>(coordinate) / static_cast<double>(cellSize) + 0.5);
			if (!std::isfinite(scaled) || scaled < static_cast<double>(std::numeric_limits<int>::min())
				|| scaled > static_cast<double>(std::numeric_limits<int>::max()))
				return false;
			center = static_cast<int>(scaled);
			return true;
		}

		[[nodiscard]] constexpr std::size_t Index(const int x, const int z) noexcept
		{
			return static_cast<std::size_t>(z) * WaterHeightfieldSimulation::kVerticesPerSide + x;
		}

		void ClearBoundaries(std::array<float, WaterHeightfieldSimulation::kValueCount>& values) noexcept
		{
			for (int i = 0; i < WaterHeightfieldSimulation::kVerticesPerSide; ++i)
			{
				values[Index(i, 0)] = 0.0f;
				values[Index(i, WaterHeightfieldSimulation::kCells)] = 0.0f;
				values[Index(0, i)] = 0.0f;
				values[Index(WaterHeightfieldSimulation::kCells, i)] = 0.0f;
			}
		}

		[[nodiscard]] float Smoothstep(const float edge0, const float edge1, const float x) noexcept
		{
			const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}
	}

	void WaterHeightfieldSimulation::Reset(const Vector2& cameraXZ, const float cellSize) noexcept
	{
		if (!std::isfinite(cameraXZ.GetX()) || !std::isfinite(cameraXZ.GetY()) || !std::isfinite(cellSize))
		{
			m_initialized = false;
			m_accumulator = 0.0f;
			return;
		}
		m_cellSize = std::max(cellSize, 0.05f);
		// Keep c*dt/cellSize <= 0.90/sqrt(2), including minimum-sized cells.
		// The safety margin keeps the clamp active instead of relying on the
		// default 2 m/s cap happening to fit at the current fixed time step.
		constexpr float cflSafetyFactor = 0.90f;
		m_waveSpeed = std::min(2.0f, cflSafetyFactor * m_cellSize / (kFixedDeltaTime * std::sqrt(2.0f)));
		int centerX = 0;
		int centerZ = 0;
		if (!CellCenter(cameraXZ.GetX(), m_cellSize, centerX) || !CellCenter(cameraXZ.GetY(), m_cellSize, centerZ))
		{
			m_initialized = false;
			m_accumulator = 0.0f;
			return;
		}
		m_centerCellX = centerX;
		m_centerCellZ = centerZ;
		m_originX = (static_cast<float>(m_centerCellX) - static_cast<float>(kCells / 2)) * m_cellSize;
		m_originZ = (static_cast<float>(m_centerCellZ) - static_cast<float>(kCells / 2)) * m_cellSize;
		m_heights.fill(0.0f);
		m_velocities.fill(0.0f);
		m_scratchHeights.fill(0.0f);
		m_scratchVelocities.fill(0.0f);
		m_accumulator = 0.0f;
		m_initialized = true;
	}

	void WaterHeightfieldSimulation::Reproject(const Vector2& cameraXZ) noexcept
	{
		if (!m_initialized)
		{
			Reset(cameraXZ, m_cellSize);
			return;
		}

		int newCenterX = 0;
		int newCenterZ = 0;
		if (!CellCenter(cameraXZ.GetX(), m_cellSize, newCenterX) || !CellCenter(cameraXZ.GetY(), m_cellSize, newCenterZ))
			return;
		const int64_t shiftX = static_cast<int64_t>(newCenterX) - static_cast<int64_t>(m_centerCellX);
		const int64_t shiftZ = static_cast<int64_t>(newCenterZ) - static_cast<int64_t>(m_centerCellZ);
		const float newOriginX = (static_cast<float>(newCenterX) - static_cast<float>(kCells / 2)) * m_cellSize;
		const float newOriginZ = (static_cast<float>(newCenterZ) - static_cast<float>(kCells / 2)) * m_cellSize;

		if (shiftX != 0 || shiftZ != 0)
		{
			m_scratchHeights.fill(0.0f);
			m_scratchVelocities.fill(0.0f);
			if (shiftX > -kVerticesPerSide && shiftX < kVerticesPerSide
				&& shiftZ > -kVerticesPerSide && shiftZ < kVerticesPerSide)
			{
				for (int z = 0; z < kVerticesPerSide; ++z)
				{
					for (int x = 0; x < kVerticesPerSide; ++x)
					{
						const int64_t sourceX = static_cast<int64_t>(x) + shiftX;
						const int64_t sourceZ = static_cast<int64_t>(z) + shiftZ;
						if (sourceX < 0 || sourceX >= kVerticesPerSide || sourceZ < 0 || sourceZ >= kVerticesPerSide)
							continue;
						const std::size_t destination = Index(x, z);
						const std::size_t source = Index(static_cast<int>(sourceX), static_cast<int>(sourceZ));
						m_scratchHeights[destination] = m_heights[source];
						m_scratchVelocities[destination] = m_velocities[source];
					}
				}
			}
			else
			{
				m_accumulator = 0.0f; // teleport: do not integrate stale time
			}
			m_heights.swap(m_scratchHeights);
			m_velocities.swap(m_scratchVelocities);
		}

		// Newly exposed borders can contain copied interior values. Dirichlet
		// borders must remain at rest before the next substep and GPU upload.
		ClearBoundaries(m_heights);
		ClearBoundaries(m_velocities);

		m_centerCellX = newCenterX;
		m_centerCellZ = newCenterZ;
		m_originX = newOriginX;
		m_originZ = newOriginZ;
	}

	void WaterHeightfieldSimulation::ApplyImpulse(const Vector2& worldXZ, const float strength) noexcept
	{
		constexpr int radius = 3;
		if (!m_initialized || !std::isfinite(worldXZ.GetX()) || !std::isfinite(worldXZ.GetY()) || !std::isfinite(strength))
			return;
		const double gridX = (static_cast<double>(worldXZ.GetX()) - static_cast<double>(m_originX)) / static_cast<double>(m_cellSize);
		const double gridZ = (static_cast<double>(worldXZ.GetY()) - static_cast<double>(m_originZ)) / static_cast<double>(m_cellSize);
		if (!std::isfinite(gridX) || !std::isfinite(gridZ)
			|| gridX < -radius || gridZ < -radius || gridX > kCells + radius || gridZ > kCells + radius)
			return;
		const int centerX = static_cast<int>(std::floor(gridX));
		const int centerZ = static_cast<int>(std::floor(gridZ));
		for (int z = centerZ - radius; z <= centerZ + radius; ++z)
		{
			for (int x = centerX - radius; x <= centerX + radius; ++x)
			{
				if (x <= 0 || z <= 0 || x >= kCells || z >= kCells)
					continue;
				const float distance = std::hypot(static_cast<float>(x) - gridX, static_cast<float>(z) - gridZ);
				if (distance > radius)
					continue;
				const float falloff = 1.0f - Smoothstep(0.0f, static_cast<float>(radius), distance);
				m_velocities[Index(x, z)] += strength * falloff;
			}
		}
	}

	void WaterHeightfieldSimulation::Step(const float deltaTime) noexcept
	{
		if (!m_initialized || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
			return;
		m_accumulator += std::min(deltaTime, 0.25f);
		int steps = 0;
		while (m_accumulator >= kFixedDeltaTime && steps < 4)
		{
			Substep();
			m_accumulator -= kFixedDeltaTime;
			++steps;
		}
		if (steps == 4 && m_accumulator >= kFixedDeltaTime)
			m_accumulator = 0.0f; // avoid a spiral of death after a long frame
	}

	void WaterHeightfieldSimulation::Substep() noexcept
	{
		m_scratchHeights.fill(0.0f);
		m_scratchVelocities.fill(0.0f);
		constexpr float dt = kFixedDeltaTime;
		const float damping = std::exp(-1.5f * dt);
		const float waveSpeedSquared = m_waveSpeed * m_waveSpeed;
		const float inverseCellArea = 1.0f / (m_cellSize * m_cellSize);
		for (int z = 1; z < kCells; ++z)
		{
			for (int x = 1; x < kCells; ++x)
			{
				const std::size_t index = Index(x, z);
				const float laplacian = (m_heights[Index(x - 1, z)] + m_heights[Index(x + 1, z)]
					+ m_heights[Index(x, z - 1)] + m_heights[Index(x, z + 1)] - 4.0f * m_heights[index]) * inverseCellArea;
				const float velocity = (m_velocities[index] + waveSpeedSquared * laplacian * dt) * damping;
				m_scratchVelocities[index] = velocity;
				m_scratchHeights[index] = m_heights[index] + velocity * dt;
			}
		}
		m_heights.swap(m_scratchHeights);
		m_velocities.swap(m_scratchVelocities);
	}
}

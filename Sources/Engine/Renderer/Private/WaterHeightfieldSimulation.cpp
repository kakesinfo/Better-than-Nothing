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

namespace BetterThanNothing
{
	namespace
	{
		[[nodiscard]] inline int CellCenter(const float coordinate, const float cellSize) noexcept
		{
			return static_cast<int>(std::floor(coordinate / cellSize + 0.5f));
		}

		[[nodiscard]] constexpr std::size_t Index(const int x, const int z) noexcept
		{
			return static_cast<std::size_t>(z) * WaterHeightfieldSimulation::kVerticesPerSide + x;
		}

		[[nodiscard]] float Smoothstep(const float edge0, const float edge1, const float x) noexcept
		{
			const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}
	}

	void WaterHeightfieldSimulation::Reset(const Vector2& cameraXZ, const float cellSize) noexcept
	{
		m_cellSize = std::max(cellSize, 0.05f);
		// Keep c*dt/cellSize <= 1/sqrt(2), including custom small cells.
		m_waveSpeed = std::min(2.0f, m_cellSize / (kFixedDeltaTime * std::sqrt(2.0f)));
		m_centerCellX = CellCenter(cameraXZ.GetX(), m_cellSize);
		m_centerCellZ = CellCenter(cameraXZ.GetY(), m_cellSize);
		m_originX = static_cast<float>(m_centerCellX - kCells / 2) * m_cellSize;
		m_originZ = static_cast<float>(m_centerCellZ - kCells / 2) * m_cellSize;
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

		const int newCenterX = CellCenter(cameraXZ.GetX(), m_cellSize);
		const int newCenterZ = CellCenter(cameraXZ.GetY(), m_cellSize);
		const int shiftX = newCenterX - m_centerCellX;
		const int shiftZ = newCenterZ - m_centerCellZ;
		const float newOriginX = static_cast<float>(newCenterX - kCells / 2) * m_cellSize;
		const float newOriginZ = static_cast<float>(newCenterZ - kCells / 2) * m_cellSize;

		if (shiftX != 0 || shiftZ != 0)
		{
			m_scratchHeights.fill(0.0f);
			m_scratchVelocities.fill(0.0f);
			if (std::abs(shiftX) < kVerticesPerSide && std::abs(shiftZ) < kVerticesPerSide)
			{
				for (int z = 0; z < kVerticesPerSide; ++z)
				{
					for (int x = 0; x < kVerticesPerSide; ++x)
					{
						const int sourceX = x + shiftX;
						const int sourceZ = z + shiftZ;
						if (sourceX < 0 || sourceX >= kVerticesPerSide || sourceZ < 0 || sourceZ >= kVerticesPerSide)
							continue;
						const std::size_t destination = Index(x, z);
						const std::size_t source = Index(sourceX, sourceZ);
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

		m_centerCellX = newCenterX;
		m_centerCellZ = newCenterZ;
		m_originX = newOriginX;
		m_originZ = newOriginZ;
	}

	void WaterHeightfieldSimulation::ApplyImpulse(const Vector2& worldXZ, const float strength) noexcept
	{
		if (!m_initialized)
			return;
		const float gridX = (worldXZ.GetX() - m_originX) / m_cellSize;
		const float gridZ = (worldXZ.GetY() - m_originZ) / m_cellSize;
		const int centerX = static_cast<int>(std::floor(gridX));
		const int centerZ = static_cast<int>(std::floor(gridZ));
		constexpr int radius = 3;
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
		if (!m_initialized || deltaTime <= 0.0f)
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

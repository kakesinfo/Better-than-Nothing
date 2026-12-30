/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace BetterThanNothing
{
	struct FixedTimestepConfig
	{
		float	 fixedDeltaTime = 1.0f / 60.0f;
		float	 maxFrameTime = 0.25f;
		uint32_t maxSubsteps = 8u;
		bool	 enableInterpolation = true;
	};

	struct FixedTimestepStepResult
	{
		uint32_t steps = 0u;
		float	 fixedDeltaTime = 1.0f / 60.0f;
		float	 alpha = 1.0f;
		float	 clampedFrameTime = 0.0f;
		bool	 capped = false;
		bool	 droppedAccumulator = false;
	};

	// Fixed-timestep simulation accumulator (Gaffer On Games: Fix Your Timestep).
	// Accumulates clamped wall deltaTime in double precision to avoid long-run float
	// drift, consumes constant fixedDeltaTime steps up to maxSubsteps, and drops
	// any excess remainder once the cap is hit to prevent a spiral of death.
	class FixedTimestepClock
	{
	public:
		static constexpr float	  kDefaultFixedDeltaTime = 1.0f / 60.0f;
		static constexpr float	  kMinFixedDeltaTime = 1e-4f;
		static constexpr float	  kMaxFixedDeltaTime = 1.0f;
		static constexpr float	  kDefaultMaxFrameTime = 0.25f;
		static constexpr uint32_t kMinSubsteps = 1u;
		static constexpr uint32_t kMaxSubsteps = 64u;

		FixedTimestepStepResult Advance(const float rawDeltaTime, const FixedTimestepConfig& config) noexcept
		{
			const float dt = (std::isfinite(config.fixedDeltaTime) && config.fixedDeltaTime > 0.0f)
								 ? std::clamp(config.fixedDeltaTime, kMinFixedDeltaTime, kMaxFixedDeltaTime)
								 : kDefaultFixedDeltaTime;
			const float maxFrame =
				(std::isfinite(config.maxFrameTime) && config.maxFrameTime > 0.0f) ? config.maxFrameTime : kDefaultMaxFrameTime;
			const uint32_t maxSteps = std::clamp(config.maxSubsteps, kMinSubsteps, kMaxSubsteps);

			const float clamped =
				(std::isfinite(rawDeltaTime) && rawDeltaTime > 0.0f) ? std::min(rawDeltaTime, maxFrame) : 0.0f;

			const double dtD = static_cast<double>(dt);
			m_accumulator += static_cast<double>(clamped);

			uint32_t steps = 0u;
			while (m_accumulator >= dtD && steps < maxSteps)
			{
				m_accumulator -= dtD;
				++steps;
			}

			FixedTimestepStepResult result{};
			result.steps = steps;
			result.fixedDeltaTime = dt;
			result.clampedFrameTime = clamped;

			if (steps == maxSteps && m_accumulator >= dtD)
			{
				result.capped = true;
				result.droppedAccumulator = true;
				m_accumulator = 0.0;
			}

			m_totalSteps += steps;
			m_simulationTime += static_cast<double>(steps) * dtD;
			// After dropping excess accumulator time, display the latest simulated state
			// (alpha = 1.0) rather than backstepping a full fixed step.
			result.alpha = (!config.enableInterpolation || result.droppedAccumulator)
							   ? 1.0f
							   : static_cast<float>(std::clamp(m_accumulator / dtD, 0.0, 1.0));
			return result;
		}

		// Clears only the fractional accumulator; monotonic total step count and
		// simulation time counters are preserved.
		void Reset() noexcept { m_accumulator = 0.0; }

		[[nodiscard]] double   GetAccumulator() const noexcept { return m_accumulator; }
		[[nodiscard]] uint64_t GetTotalSteps() const noexcept { return m_totalSteps; }
		[[nodiscard]] double   GetSimulationTime() const noexcept { return m_simulationTime; }

	private:
		double	 m_accumulator = 0.0;
		uint64_t m_totalSteps = 0u;
		double	 m_simulationTime = 0.0;
	};
}
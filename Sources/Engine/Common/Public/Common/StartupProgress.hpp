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

#include <Common/JobSystem.hpp>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace BetterThanNothing
{
	struct StartupProgressSample
	{
		bool		active = false;
		float		progress = 0.0f;
		uint32_t	completedUnits = 0;
		uint32_t	totalUnits = 0;
		std::string stepLabel;
		std::string detailLabel;
	};

	// Thread-safe startup progress aggregator combining an atomic step label
	// with an optional active JobCounter for lock-free worker updates and
	// mutex-guarded snapshot polling by the UI thread.
	//
	// Lifetime & contract:
	// - stepLabel and unitName pointers MUST have static storage duration
	//   (e.g. string literals).
	// - A StageScope (and its active JobCounter*) MUST be destroyed before the
	//   JobCounter it references.
	// - BeginStage() replaces any currently active stage while preserving
	//   monotonic progress via std::max.
	class StartupProgressTracker
	{
	public:
		class StageScope
		{
		public:
			StageScope(
				StartupProgressTracker* tracker,
				const char*				stepLabel,
				const float				stageBase,
				const float				stageWeight,
				const JobCounter*		counter = nullptr,
				const uint32_t			totalUnits = 0,
				const char*				unitName = nullptr) noexcept
				: m_tracker(tracker)
			{
				if (m_tracker)
					m_tracker->BeginStage(stepLabel, stageBase, stageWeight, counter, totalUnits, unitName);
			}

			~StageScope() noexcept
			{
				if (m_tracker)
					m_tracker->EndStage();
			}

			StageScope(const StageScope&) = delete;
			StageScope& operator=(const StageScope&) = delete;
			StageScope(StageScope&&) = delete;
			StageScope& operator=(StageScope&&) = delete;

		private:
			StartupProgressTracker* m_tracker = nullptr;
		};

		StartupProgressTracker() = default;
		~StartupProgressTracker() = default;

		StartupProgressTracker(const StartupProgressTracker&) = delete;
		StartupProgressTracker& operator=(const StartupProgressTracker&) = delete;
		StartupProgressTracker(StartupProgressTracker&&) = delete;
		StartupProgressTracker& operator=(StartupProgressTracker&&) = delete;

		void BeginStage(
			const char*		  stepLabel,
			const float		  stageBase,
			const float		  stageWeight,
			const JobCounter* counter = nullptr,
			const uint32_t	  totalUnits = 0,
			const char*		  unitName = nullptr)
		{
			m_stepLabel.store(stepLabel ? stepLabel : "Initializing...", std::memory_order_release);
			const float clampedBase = std::clamp(stageBase, 0.0f, 1.0f);
			const float clampedWeight = std::max(stageWeight, 0.0f);

			std::lock_guard lock(m_mutex);
			m_stageBase = clampedBase;
			m_stageWeight = clampedWeight;
			m_activeCounter = counter;
			m_activeTotal = counter ? totalUnits : 0u;
			m_unitName = unitName ? unitName : "";
			m_completedProgress = std::max(m_completedProgress, clampedBase);
		}

		void SetStepLabel(const char* stepLabel) noexcept
		{
			m_stepLabel.store(stepLabel ? stepLabel : "Initializing...", std::memory_order_release);
		}

		void AdvanceProgress(const float progress)
		{
			const float clamped = std::clamp(progress, 0.0f, 1.0f);
			std::lock_guard lock(m_mutex);
			m_completedProgress = std::max(m_completedProgress, clamped);
		}

		void EndStage()
		{
			std::lock_guard lock(m_mutex);
			m_activeCounter = nullptr;
			m_activeTotal = 0u;
			m_unitName = "";
			m_completedProgress = std::max(m_completedProgress, std::clamp(m_stageBase + m_stageWeight, 0.0f, 1.0f));
		}

		void MarkFinished()
		{
			m_stepLabel.store("Ready", std::memory_order_release);
			std::lock_guard lock(m_mutex);
			m_activeCounter = nullptr;
			m_activeTotal = 0u;
			m_unitName = "";
			m_completedProgress = 1.0f;
			m_finished = true;
		}

		[[nodiscard]] const char* GetStepLabel() const noexcept
		{
			return m_stepLabel.load(std::memory_order_acquire);
		}

		[[nodiscard]] StartupProgressSample Sample() const
		{
			StartupProgressSample sample{};
			const char*			  label = m_stepLabel.load(std::memory_order_acquire);
			sample.stepLabel = label ? label : "Initializing...";

			std::lock_guard lock(m_mutex);
			sample.active = !m_finished;
			float computed = m_completedProgress;

			if (m_activeCounter != nullptr && m_activeTotal > 0u)
			{
				const uint32_t pending = std::min(m_activeCounter->GetPending(), m_activeTotal);
				const uint32_t done = m_activeTotal - pending;
				sample.completedUnits = done;
				sample.totalUnits = m_activeTotal;

				const float fraction = static_cast<float>(done) / static_cast<float>(m_activeTotal);
				computed = std::max(computed, m_stageBase + m_stageWeight * fraction);

				if (m_unitName && m_unitName[0] != '\0')
					sample.detailLabel = std::to_string(done) + " / " + std::to_string(m_activeTotal) + " " + m_unitName;
				else
					sample.detailLabel = std::to_string(done) + " / " + std::to_string(m_activeTotal);
			}

			sample.progress = std::clamp(computed, 0.0f, 1.0f);
			return sample;
		}

	private:
		std::atomic<const char*> m_stepLabel{"Initializing..."};
		mutable std::mutex		 m_mutex;
		float					 m_completedProgress = 0.0f;
		float					 m_stageBase = 0.0f;
		float					 m_stageWeight = 0.0f;
		const JobCounter*		 m_activeCounter = nullptr;
		uint32_t				 m_activeTotal = 0u;
		const char*				 m_unitName = "";
		bool					 m_finished = false;
	};
}

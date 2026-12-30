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

#include <Renderer/RenderFrameSnapshot.hpp>

#include <condition_variable>
#include <mutex>
#include <utility>

namespace BetterThanNothing
{
	// Single-slot blocking mailbox connecting the gameplay producer thread and the
	// render consumer thread. Policy:
	// - In-order delivery, zero dropped snapshots, natural backpressure: Publish()
	//   blocks until the render thread consumes the pending snapshot.
	// - When the render thread stalls, the gameplay thread blocks inside Publish();
	//   on resume, FixedTimestepClock clamps incoming frame time and caps catch-up
	//   substeps (dropping excess accumulator time) so a stall cannot trigger a
	//   spiral of death.
	// - Interpolation alpha is sampled at snapshot extraction time immediately
	//   before Publish(), so each snapshot is immutable and self-contained for
	//   deterministic replay and race-free rendering.
	// - Swaps buffers to preserve vector capacities in steady state and supports
	//   deadlock-free shutdown from either side.
	class FramePipeline
	{
	public:
		bool Publish(RenderFrameSnapshot& producerBuffer)
		{
			std::unique_lock lock(m_mutex);
			m_cv.wait(lock, [this]() { return !m_hasPending || m_stopped; });
			if (m_stopped)
				return false;

			std::swap(producerBuffer, m_mailbox);
			m_hasPending = true;
			m_cv.notify_all();
			return true;
		}

		bool Acquire(RenderFrameSnapshot& consumerBuffer)
		{
			std::unique_lock lock(m_mutex);
			m_cv.wait(lock, [this]() { return m_hasPending || m_stopped; });
			if (!m_hasPending)
				return false;

			std::swap(consumerBuffer, m_mailbox);
			m_hasPending = false;
			m_cv.notify_all();
			return true;
		}

		void Stop()
		{
			std::lock_guard lock(m_mutex);
			m_stopped = true;
			m_cv.notify_all();
		}

		[[nodiscard]] bool IsStopped() const
		{
			std::lock_guard lock(m_mutex);
			return m_stopped;
		}

	private:
		RenderFrameSnapshot		m_mailbox;
		bool					m_hasPending = false;
		bool					m_stopped = false;
		mutable std::mutex		m_mutex;
		std::condition_variable m_cv;
	};
}

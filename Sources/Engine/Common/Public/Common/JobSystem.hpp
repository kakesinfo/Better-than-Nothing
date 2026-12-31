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

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace BetterThanNothing
{
	// Note on audio thread boundary (issue #24):
	// The future real-time 3D audio mixer/output thread MUST remain a dedicated
	// real-time thread outside JobSystem. It must never contend on the worker
	// queue mutex or block on JobCounter::Wait().

	class JobCounter
	{
	public:
		explicit JobCounter(uint32_t initialCount = 0) noexcept;

		JobCounter(const JobCounter&) = delete;
		JobCounter& operator=(const JobCounter&) = delete;
		JobCounter(JobCounter&&) = delete;
		JobCounter& operator=(JobCounter&&) = delete;

		void Add(uint32_t count = 1);
		void Done();
		void Wait();

		[[nodiscard]] uint32_t GetPending() const noexcept;
		[[nodiscard]] bool	   IsComplete() const noexcept;

	private:
		mutable std::mutex		m_mutex;
		std::condition_variable m_cv;
		std::atomic<uint32_t>	m_pending{0};
		bool					m_notified = true;
	};

	class JobSystem
	{
	public:
		explicit JobSystem(uint32_t workerCount = 0);
		~JobSystem();

		JobSystem(const JobSystem&) = delete;
		JobSystem& operator=(const JobSystem&) = delete;
		JobSystem(JobSystem&&) = delete;
		JobSystem& operator=(JobSystem&&) = delete;

		void Submit(std::function<void()> task, JobCounter* counter = nullptr);
		void Dispatch(uint32_t count, const std::function<void(uint32_t)>& task, JobCounter* counter = nullptr);
		// DETERMINISM CONTRACT:
		// ParallelFor is deterministic IF AND ONLY IF:
		//   1. Each task writes only to memory locations indexed by its own index
		//      (e.g., output[i], scratch[chunkIdx]).
		//   2. No task reads mutable state written by another task in the same batch.
		//   3. Results are merged sequentially in index order after the barrier.
		// Violating these rules introduces non-determinism regardless of seed.
		// Exceptions thrown by individual tasks are caught, logged, and isolated
		// per index across all execution paths so remaining indices still run.
		// For RNG inside ParallelFor, create a per-index RandomStream(masterSeed, domain, i)
		// rather than sharing a mutable RNG across tasks.
		void ParallelFor(uint32_t count, const std::function<void(uint32_t)>& task, uint32_t grainSize = 0);
		void Wait(JobCounter& counter);
		void Shutdown();

		[[nodiscard]] uint32_t GetWorkerCount() const noexcept { return m_workerCount; }

	private:
		struct JobEntry
		{
			std::function<void()> task;
			JobCounter*			  counter = nullptr;
		};

		void WorkerLoop(std::stop_token stopToken);
		void ExecuteJob(JobEntry& entry);

		uint32_t				  m_workerCount = 0;
		std::vector<std::jthread> m_workers;
		std::deque<JobEntry>	  m_queue;
		std::mutex				  m_queueMutex;
		std::condition_variable	  m_queueCv;
		std::atomic<uint32_t>	  m_waitingWorkers{0};
		bool					  m_stopping = false;
	};
}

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

#include <Common/JobSystem.hpp>
#include <Common/Logger.hpp>

#include <algorithm>
#include <chrono>
#include <exception>

namespace BetterThanNothing
{
	namespace
	{
		thread_local JobSystem* t_currentJobSystem = nullptr;
	}

	JobCounter::JobCounter(const uint32_t initialCount) noexcept : m_pending(initialCount), m_notified(initialCount == 0u) {}

	void JobCounter::Add(const uint32_t count)
	{
		if (count == 0)
			return;
		std::lock_guard lock(m_mutex);
		m_notified = false;
		m_pending.fetch_add(count, std::memory_order_acq_rel);
	}

	void JobCounter::Done()
	{
		if (m_pending.fetch_sub(1u, std::memory_order_acq_rel) == 1u)
		{
			std::lock_guard lock(m_mutex);
			if (m_pending.load(std::memory_order_acquire) == 0u)
			{
				m_notified = true;
				m_cv.notify_all();
			}
		}
	}

	void JobCounter::Wait()
	{
		std::unique_lock lock(m_mutex);
		m_cv.wait(lock, [this]() { return m_notified && m_pending.load(std::memory_order_acquire) == 0u; });
	}

	uint32_t JobCounter::GetPending() const noexcept
	{
		return m_pending.load(std::memory_order_acquire);
	}

	bool JobCounter::IsComplete() const noexcept
	{
		return m_pending.load(std::memory_order_acquire) == 0u;
	}

	JobSystem::JobSystem(const uint32_t workerCount)
	{
		const uint32_t hw = std::thread::hardware_concurrency();
		m_workerCount = (workerCount > 0) ? workerCount : std::max(2u, hw > 1u ? hw - 1u : 2u);
		m_workers.reserve(m_workerCount);

		for (uint32_t i = 0; i < m_workerCount; ++i)
		{
			m_workers.emplace_back([this](std::stop_token stopToken) { WorkerLoop(stopToken); });
		}
	}

	JobSystem::~JobSystem()
	{
		Shutdown();
	}

	void JobSystem::Submit(std::function<void()> task, JobCounter* counter)
	{
		if (!task)
			return;

		if (counter)
			counter->Add(1);

		bool runInline = false;
		{
			std::lock_guard lock(m_queueMutex);
			if (m_stopping)
			{
				runInline = true;
			}
			else
			{
				m_queue.push_back(JobEntry{std::move(task), counter});
			}
		}

		if (runInline)
		{
			JobEntry inlineEntry{std::move(task), counter};
			ExecuteJob(inlineEntry);
			return;
		}

		m_queueCv.notify_one();
	}

	void JobSystem::Dispatch(const uint32_t count, const std::function<void(uint32_t)>& task, JobCounter* counter)
	{
		if (count == 0 || !task)
			return;

		if (counter)
			counter->Add(count);

		bool runInline = false;
		{
			std::lock_guard lock(m_queueMutex);
			if (m_stopping)
			{
				runInline = true;
			}
			else
			{
				for (uint32_t i = 0; i < count; ++i)
				{
					m_queue.push_back(JobEntry{[task, i]() { task(i); }, counter});
				}
			}
		}

		if (runInline)
		{
			for (uint32_t i = 0; i < count; ++i)
			{
				JobEntry inlineEntry{[task, i]() { task(i); }, counter};
				ExecuteJob(inlineEntry);
			}
			return;
		}

		m_queueCv.notify_all();
	}

	void JobSystem::ParallelFor(const uint32_t count, const std::function<void(uint32_t)>& task, const uint32_t grainSize)
	{
		if (count == 0 || !task)
			return;

		if (count == 1)
		{
			task(0);
			return;
		}

		// In single-worker / deterministic mode, run strictly sequentially on
		// the calling thread with zero concurrency.
		if (m_workerCount <= 1u)
		{
			try
			{
				for (uint32_t i = 0u; i < count; ++i)
					task(i);
			}
			catch (const std::exception& e)
			{
				Logger::Log<ERROR>("Unhandled exception in JobSystem ParallelFor caller: {}", e.what());
			}
			catch (...)
			{
				Logger::Log<ERROR>("Unhandled unknown exception in JobSystem ParallelFor caller");
			}
			return;
		}

		const uint32_t workerSlots = std::max(1u, m_workerCount);
		const uint32_t chunkSize = (grainSize > 0u) ? grainSize : std::max(1u, count / (workerSlots * 8u));
		const uint32_t numChunks = (count + chunkSize - 1u) / chunkSize;
		const uint32_t workerJobs = std::min(m_workerCount, numChunks > 1u ? numChunks - 1u : 0u);

		std::atomic<uint32_t> nextIndex{0u};
		JobCounter			  counter;

		auto runLoop = [&nextIndex, count, chunkSize, &task]() {
			for (;;)
			{
				const uint32_t start = nextIndex.fetch_add(chunkSize, std::memory_order_relaxed);
				if (start >= count)
					break;
				const uint32_t end = std::min(start + chunkSize, count);
				for (uint32_t i = start; i < end; ++i)
					task(i);
			}
		};

		if (workerJobs > 0u)
		{
			bool pushed = false;
			{
				std::lock_guard lock(m_queueMutex);
				if (!m_stopping)
				{
					counter.Add(workerJobs);
					for (uint32_t w = 0u; w < workerJobs; ++w)
						m_queue.push_back(JobEntry{runLoop, &counter});
					pushed = true;
				}
			}
			if (pushed)
				m_queueCv.notify_all();
		}

		try
		{
			runLoop();
		}
		catch (const std::exception& e)
		{
			Logger::Log<ERROR>("Unhandled exception in JobSystem ParallelFor caller: {}", e.what());
		}
		catch (...)
		{
			Logger::Log<ERROR>("Unhandled unknown exception in JobSystem ParallelFor caller");
		}

		Wait(counter);
	}

	void JobSystem::Wait(JobCounter& counter)
	{
		if (t_currentJobSystem != this)
		{
			counter.Wait();
			return;
		}

		// Cooperative pumping on worker threads prevents nested Wait() deadlocks
		// even when nesting depth exceeds the worker pool size.
		while (!counter.IsComplete())
		{
			JobEntry entry{};
			bool	 hasJob = false;
			{
				std::unique_lock lock(m_queueMutex);
				if (m_queue.empty())
				{
					m_waitingWorkers.fetch_add(1u, std::memory_order_acq_rel);
					m_queueCv.wait_for(lock, std::chrono::microseconds(200), [this, &counter]() {
						return !m_queue.empty() || counter.IsComplete() || m_stopping;
					});
					m_waitingWorkers.fetch_sub(1u, std::memory_order_relaxed);
				}
				if (!m_queue.empty())
				{
					entry = std::move(m_queue.front());
					m_queue.pop_front();
					hasJob = true;
				}
			}

			if (hasJob)
				ExecuteJob(entry);
		}

		// Always synchronize with Done()'s mutex release before returning so
		// callers can safely destroy stack-allocated JobCounters immediately.
		counter.Wait();
	}

	void JobSystem::Shutdown()
	{
		std::vector<std::jthread> workersToJoin;
		{
			std::lock_guard lock(m_queueMutex);
			if (m_stopping && m_workers.empty())
				return;
			m_stopping = true;
			for (auto& worker : m_workers)
				worker.request_stop();
			workersToJoin = std::move(m_workers);
			m_workers.clear();
		}

		m_queueCv.notify_all();

		for (auto& worker : workersToJoin)
		{
			if (worker.joinable())
				worker.join();
		}
	}

	void JobSystem::WorkerLoop(std::stop_token stopToken)
	{
		t_currentJobSystem = this;

		for (;;)
		{
			JobEntry entry{};
			{
				std::unique_lock lock(m_queueMutex);
				m_queueCv.wait(lock, [this, &stopToken]() {
					return !m_queue.empty() || m_stopping || stopToken.stop_requested();
				});

				if (m_queue.empty())
				{
					if (m_stopping || stopToken.stop_requested())
						break;
					continue;
				}

				entry = std::move(m_queue.front());
				m_queue.pop_front();
			}

			ExecuteJob(entry);
		}

		t_currentJobSystem = nullptr;
	}

	void JobSystem::ExecuteJob(JobEntry& entry)
	{
		try
		{
			if (entry.task)
				entry.task();
		}
		catch (const std::exception& e)
		{
			Logger::Log<ERROR>("Unhandled exception in JobSystem worker: {}", e.what());
		}
		catch (...)
		{
			Logger::Log<ERROR>("Unhandled unknown exception in JobSystem worker");
		}

		if (entry.counter)
			entry.counter->Done();

		// Wake any worker thread cooperatively waiting in Wait().
		if (m_waitingWorkers.load(std::memory_order_acquire) > 0)
		{
			std::lock_guard lock(m_queueMutex);
			m_queueCv.notify_all();
		}
	}
}

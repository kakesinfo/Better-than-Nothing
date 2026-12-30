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

	JobCounter::JobCounter(const uint32_t initialCount) noexcept : m_pending(initialCount) {}

	void JobCounter::Add(const uint32_t count)
	{
		if (count == 0)
			return;
		std::lock_guard lock(m_mutex);
		m_pending += count;
	}

	void JobCounter::Done()
	{
		std::lock_guard lock(m_mutex);
		if (m_pending > 0)
		{
			--m_pending;
			if (m_pending == 0)
				m_cv.notify_all();
		}
	}

	void JobCounter::Wait()
	{
		std::unique_lock lock(m_mutex);
		m_cv.wait(lock, [this]() { return m_pending == 0; });
	}

	uint32_t JobCounter::GetPending() const noexcept
	{
		std::lock_guard lock(m_mutex);
		return m_pending;
	}

	bool JobCounter::IsComplete() const noexcept
	{
		std::lock_guard lock(m_mutex);
		return m_pending == 0;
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

	void JobSystem::ParallelFor(const uint32_t count, const std::function<void(uint32_t)>& task)
	{
		if (count == 0 || !task)
			return;

		if (count == 1)
		{
			task(0);
			return;
		}

		JobCounter counter;
		Dispatch(count, task, &counter);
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

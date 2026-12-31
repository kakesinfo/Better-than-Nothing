#include <Common/JobSystem.hpp>
#include <Common/Random.hpp>
#include <atomic>
#include <chrono>
#include <gtest/gtest.h>
#include <mutex>
#include <numeric>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace BetterThanNothing;

TEST(JobSystemTest, RunsBatchAcrossMultipleWorkersWithCorrectResults)
{
	constexpr uint32_t kWorkerCount = 4;
	constexpr uint32_t kJobCount = 64;

	JobSystem			 jobSystem(kWorkerCount);
	std::vector<int>	 results(kJobCount, 0);
	std::mutex			 threadSetMutex;
	std::set<std::thread::id> threadIds;

	JobCounter counter;
	jobSystem.Dispatch(
		kJobCount,
		[&](const uint32_t index) {
			{
				std::lock_guard lock(threadSetMutex);
				threadIds.insert(std::this_thread::get_id());
			}
			// Tiny work so multiple workers pick up jobs concurrently.
			std::this_thread::sleep_for(std::chrono::microseconds(200));
			results[index] = static_cast<int>(index * index + 3);
		},
		&counter);

	jobSystem.Wait(counter);
	EXPECT_TRUE(counter.IsComplete());
	EXPECT_GE(threadIds.size(), 2u);

	for (uint32_t i = 0; i < kJobCount; ++i)
		EXPECT_EQ(results[i], static_cast<int>(i * i + 3));
}

TEST(JobSystemTest, ParallelForHandlesZeroOneAndManyItems)
{
	JobSystem jobSystem(2);

	int zeroHits = 0;
	jobSystem.ParallelFor(0u, [&](uint32_t) { ++zeroHits; });
	EXPECT_EQ(zeroHits, 0);

	int oneHit = 0;
	jobSystem.ParallelFor(1u, [&](const uint32_t i) { oneHit += static_cast<int>(i + 1); });
	EXPECT_EQ(oneHit, 1);

	constexpr uint32_t kCount = 256;
	std::vector<int>   data(kCount, 0);
	jobSystem.ParallelFor(kCount, [&](const uint32_t i) { data[i] = static_cast<int>(i + 1); });

	const int sum = std::accumulate(data.begin(), data.end(), 0);
	EXPECT_EQ(sum, static_cast<int>(kCount * (kCount + 1) / 2));
}

TEST(JobSystemTest, NestedWaitDoesNotDeadlock)
{
	// Pool has only 2 workers, yet we nest 4 levels deep of Submit+Wait.
	JobSystem		  jobSystem(2);
	std::atomic<int>  completed{0};

	std::function<void(int)> recurse = [&](const int depth) {
		if (depth > 0)
		{
			JobCounter childCounter;
			jobSystem.Submit([&, depth]() { recurse(depth - 1); }, &childCounter);
			jobSystem.Submit([&, depth]() { recurse(depth - 1); }, &childCounter);
			jobSystem.Wait(childCounter);
		}
		completed.fetch_add(1, std::memory_order_relaxed);
	};

	JobCounter rootCounter;
	jobSystem.Submit([&]() { recurse(3); }, &rootCounter);
	jobSystem.Wait(rootCounter);

	// Full binary tree of depth 3 has 1 + 2 + 4 + 8 = 15 nodes.
	EXPECT_EQ(completed.load(std::memory_order_relaxed), 15);
}

TEST(JobSystemTest, ExceptionInsideJobStillCompletesCounter)
{
	JobSystem		 jobSystem(2);
	std::atomic<int> okCount{0};
	JobCounter		 counter;

	jobSystem.Submit([]() { throw std::runtime_error("intentional test failure"); }, &counter);
	jobSystem.Submit([&]() { okCount.fetch_add(1, std::memory_order_relaxed); }, &counter);

	jobSystem.Wait(counter);
	EXPECT_TRUE(counter.IsComplete());
	EXPECT_EQ(okCount.load(std::memory_order_relaxed), 1);
}

TEST(JobSystemTest, ShutdownIsIdempotentAndDrainsQueuedJobs)
{
	JobSystem		 jobSystem(2);
	std::atomic<int> executed{0};

	constexpr int kJobs = 32;
	for (int i = 0; i < kJobs; ++i)
	{
		jobSystem.Submit([&]() { executed.fetch_add(1, std::memory_order_relaxed); });
	}

	jobSystem.Shutdown();
	jobSystem.Shutdown(); // must be a safe no-op

	EXPECT_EQ(executed.load(std::memory_order_relaxed), kJobs);
}

TEST(JobSystemDeterminism, ParallelForProducesSameResultRegardlessOfWorkerCount)
{
	constexpr uint32_t kCount = 4096u;
	constexpr uint64_t kMasterSeed = 0x123456789ABCDEF0ull;

	std::vector<float> reference(kCount, 0.0f);
	JobSystem		   singleWorker(1u);
	EXPECT_EQ(singleWorker.GetWorkerCount(), 1u);
	singleWorker.ParallelFor(kCount, [&](const uint32_t i) {
		RandomStream rng(kMasterSeed, RandomDomain::ProceduralGeneration, i);
		reference[i] = rng.NextFloat() + rng.NextRange(-1.0f, 1.0f);
	});

	for (const uint32_t workers : {2u, 4u, 8u})
	{
		JobSystem		   multiWorker(workers);
		std::vector<float> result(kCount, 0.0f);
		multiWorker.ParallelFor(kCount, [&](const uint32_t i) {
			RandomStream rng(kMasterSeed, RandomDomain::ProceduralGeneration, i);
			result[i] = rng.NextFloat() + rng.NextRange(-1.0f, 1.0f);
		});
		EXPECT_EQ(reference, result) << "Mismatch with " << workers << " workers";
	}
}

TEST(JobSystemDeterminism, SingleWorkerSubmitDispatchWaitWorksLikeTerrainBuilder)
{
	JobSystem		   singleWorker(1u);
	JobCounter		   counter;
	std::vector<int>   order;
	constexpr uint32_t kItems = 16u;
	std::vector<int>   results(kItems, -1);

	singleWorker.Submit([&]() { order.push_back(100); }, &counter);
	singleWorker.Submit([&]() { order.push_back(200); }, &counter);
	singleWorker.Dispatch(kItems, [&](const uint32_t i) { results[i] = static_cast<int>(i * 2u + 1u); }, &counter);
	singleWorker.Wait(counter);

	EXPECT_TRUE(counter.IsComplete());
	ASSERT_EQ(order.size(), 2u);
	EXPECT_EQ(order[0], 100);
	EXPECT_EQ(order[1], 200);
	for (uint32_t i = 0u; i < kItems; ++i)
		EXPECT_EQ(results[i], static_cast<int>(i * 2u + 1u));
}

TEST(JobSystemDeterminism, ParallelForEdgeCasesAndExceptionConsistency)
{
	JobSystem singleWorker(1u);
	int		  zeroHits = 0;
	singleWorker.ParallelFor(0u, [&](uint32_t) { ++zeroHits; });
	EXPECT_EQ(zeroHits, 0);

	int oneHit = 0;
	singleWorker.ParallelFor(1u, [&](const uint32_t i) { oneHit = static_cast<int>(i + 42u); });
	EXPECT_EQ(oneHit, 42);

	constexpr uint32_t kCount = 64u;
	constexpr uint32_t kThrowIdx = 17u;

	std::vector<int> seqResults(kCount, -1);
	singleWorker.ParallelFor(kCount, [&](const uint32_t i) {
		if (i == kThrowIdx)
			throw std::runtime_error("intentional task failure");
		seqResults[i] = static_cast<int>(i + 1u);
	});

	JobSystem		 multiWorker(4u);
	std::vector<int> parResults(kCount, -1);
	multiWorker.ParallelFor(kCount, [&](const uint32_t i) {
		if (i == kThrowIdx)
			throw std::runtime_error("intentional task failure");
		parResults[i] = static_cast<int>(i + 1u);
	});

	EXPECT_EQ(seqResults[kThrowIdx], -1);
	EXPECT_EQ(seqResults, parResults);
}

TEST(JobSystemTest, DefaultWorkerCountIsAtLeastTwo)
{
	JobSystem jobSystem;
	EXPECT_GE(jobSystem.GetWorkerCount(), 2u);
}

TEST(JobSystemTest, ParallelForWithCustomGrainSizeAndLargeCount)
{
	constexpr uint32_t kCount = 4096;
	JobSystem		   jobSystem(4);

	std::vector<int>		  defaultResults(kCount, 0);
	std::mutex				  threadSetMutex;
	std::set<std::thread::id> threadIds;

	jobSystem.ParallelFor(kCount, [&](const uint32_t i) {
		if ((i & 127u) == 0u)
		{
			std::lock_guard lock(threadSetMutex);
			threadIds.insert(std::this_thread::get_id());
		}
		defaultResults[i] = static_cast<int>(i * 3u + 7u);
	});

	for (uint32_t i = 0; i < kCount; ++i)
		EXPECT_EQ(defaultResults[i], static_cast<int>(i * 3u + 7u));
	EXPECT_GE(threadIds.size(), 1u);

	std::vector<int> customResults(kCount, 0);
	jobSystem.ParallelFor(
		kCount,
		[&](const uint32_t i) { customResults[i] = static_cast<int>(i + 1u); },
		17u);

	const int64_t expectedSum = static_cast<int64_t>(kCount) * (kCount + 1) / 2;
	const int64_t actualSum = std::accumulate(customResults.begin(), customResults.end(), int64_t{0});
	EXPECT_EQ(actualSum, expectedSum);
}

TEST(JobSystemTest, JobCounterAtomicDoneStressIsRaceFree)
{
	JobSystem jobSystem(4);

	for (int iter = 0; iter < 50; ++iter)
	{
		JobCounter		 counter;
		std::atomic<int> count{0};
		jobSystem.Dispatch(
			16u,
			[&](uint32_t) { count.fetch_add(1, std::memory_order_relaxed); },
			&counter);
		jobSystem.Wait(counter);
		EXPECT_EQ(count.load(std::memory_order_relaxed), 16);
		EXPECT_TRUE(counter.IsComplete());
	}
}

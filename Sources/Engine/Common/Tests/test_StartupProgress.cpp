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
#include <Common/StartupProgress.hpp>
#include <atomic>
#include <gtest/gtest.h>
#include <thread>

using namespace BetterThanNothing;

TEST(StartupProgressTest, InitialSampleIsActiveAtZero)
{
	StartupProgressTracker tracker;
	const auto			   sample = tracker.Sample();
	EXPECT_TRUE(sample.active);
	EXPECT_FLOAT_EQ(sample.progress, 0.0f);
	EXPECT_EQ(sample.completedUnits, 0u);
	EXPECT_EQ(sample.totalUnits, 0u);
	EXPECT_EQ(sample.stepLabel, "Initializing...");
	EXPECT_TRUE(sample.detailLabel.empty());
}

TEST(StartupProgressTest, StageScopeTracksJobCounterProgress)
{
	StartupProgressTracker tracker;
	JobCounter			   counter(4u);

	{
		StartupProgressTracker::StageScope stage(&tracker, "Compiling shaders...", 0.0f, 0.40f, &counter, 4u, "shaders");

		auto s0 = tracker.Sample();
		EXPECT_TRUE(s0.active);
		EXPECT_EQ(s0.stepLabel, "Compiling shaders...");
		EXPECT_EQ(s0.completedUnits, 0u);
		EXPECT_EQ(s0.totalUnits, 4u);
		EXPECT_NEAR(s0.progress, 0.0f, 1e-5f);
		EXPECT_EQ(s0.detailLabel, "0 / 4 shaders");

		counter.Done();
		counter.Done();
		auto s1 = tracker.Sample();
		EXPECT_EQ(s1.completedUnits, 2u);
		EXPECT_EQ(s1.totalUnits, 4u);
		EXPECT_NEAR(s1.progress, 0.20f, 1e-5f);
		EXPECT_EQ(s1.detailLabel, "2 / 4 shaders");

		counter.Done();
		counter.Done();
		auto s2 = tracker.Sample();
		EXPECT_EQ(s2.completedUnits, 4u);
		EXPECT_NEAR(s2.progress, 0.40f, 1e-5f);
		EXPECT_EQ(s2.detailLabel, "4 / 4 shaders");
	}

	auto after = tracker.Sample();
	EXPECT_NEAR(after.progress, 0.40f, 1e-5f);
	EXPECT_EQ(after.completedUnits, 0u);
	EXPECT_EQ(after.totalUnits, 0u);
	EXPECT_TRUE(after.detailLabel.empty());
}

TEST(StartupProgressTest, ProgressIsMonotonicAndMarkFinishedCompletes)
{
	StartupProgressTracker tracker;
	tracker.BeginStage("Stage A", 0.30f, 0.20f);
	tracker.AdvanceProgress(0.65f);
	tracker.EndStage();

	EXPECT_NEAR(tracker.Sample().progress, 0.65f, 1e-5f);

	// Regressing base/progress must not move progress backwards.
	tracker.BeginStage("Stage B", 0.20f, 0.10f);
	tracker.AdvanceProgress(0.10f);
	EXPECT_NEAR(tracker.Sample().progress, 0.65f, 1e-5f);
	tracker.EndStage();
	EXPECT_NEAR(tracker.Sample().progress, 0.65f, 1e-5f);

	tracker.MarkFinished();
	const auto done = tracker.Sample();
	EXPECT_FALSE(done.active);
	EXPECT_FLOAT_EQ(done.progress, 1.0f);
	EXPECT_EQ(done.stepLabel, "Ready");
}

TEST(StartupProgressTest, ConcurrentPollingWithJobSystemIsRaceFree)
{
	constexpr uint32_t	   kJobs = 64u;
	JobSystem			   pool(4u);
	StartupProgressTracker tracker;
	JobCounter			   counter;
	std::atomic<bool>	   done{false};

	std::jthread reader([&]() {
		float prev = 0.0f;
		while (!done.load(std::memory_order_acquire))
		{
			const auto sample = tracker.Sample();
			EXPECT_GE(sample.progress, prev);
			EXPECT_LE(sample.progress, 1.0f);
			prev = sample.progress;
		}
	});

	pool.Dispatch(
		kJobs,
		[](const uint32_t) {
			std::this_thread::yield();
		},
		&counter);
	{
		StartupProgressTracker::StageScope stage(&tracker, "Working...", 0.10f, 0.80f, &counter, kJobs, "items");
		pool.Wait(counter);
	}
	tracker.MarkFinished();
	done.store(true, std::memory_order_release);
	reader.join();

	const auto finalSample = tracker.Sample();
	EXPECT_FALSE(finalSample.active);
	EXPECT_FLOAT_EQ(finalSample.progress, 1.0f);
}

TEST(StartupProgressTest, HandlesNullTrackerZeroTotalAndUnpairedCalls)
{
	// StageScope with nullptr tracker must be a safe no-op.
	{
		StartupProgressTracker::StageScope noop(nullptr, "Noop", 0.0f, 1.0f);
		(void)noop;
	}

	StartupProgressTracker tracker;
	// EndStage without BeginStage must keep progress valid and active.
	tracker.EndStage();
	EXPECT_TRUE(tracker.Sample().active);
	EXPECT_FLOAT_EQ(tracker.Sample().progress, 0.0f);

	// Non-null counter with totalUnits == 0 must not produce detail text or divide by zero.
	JobCounter emptyCounter(0u);
	tracker.BeginStage("Empty stage", 0.25f, 0.15f, &emptyCounter, 0u, "items");
	const auto emptySample = tracker.Sample();
	EXPECT_EQ(emptySample.completedUnits, 0u);
	EXPECT_EQ(emptySample.totalUnits, 0u);
	EXPECT_TRUE(emptySample.detailLabel.empty());
	EXPECT_NEAR(emptySample.progress, 0.25f, 1e-5f);

	// Nested BeginStage overwrites active stage while keeping progress monotonic.
	tracker.BeginStage("Outer", 0.40f, 0.40f);
	tracker.AdvanceProgress(0.55f);
	tracker.BeginStage("Inner", 0.45f, 0.10f);
	EXPECT_NEAR(tracker.Sample().progress, 0.55f, 1e-5f);
	EXPECT_EQ(tracker.Sample().stepLabel, "Inner");

	// MarkFinished mid-stage finishes cleanly.
	tracker.MarkFinished();
	const auto finished = tracker.Sample();
	EXPECT_FALSE(finished.active);
	EXPECT_FLOAT_EQ(finished.progress, 1.0f);
	EXPECT_EQ(finished.stepLabel, "Ready");
}

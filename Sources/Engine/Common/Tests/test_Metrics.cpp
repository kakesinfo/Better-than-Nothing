#include <Common/Metrics.hpp>
#include <gtest/gtest.h>
#include <thread>
#include <vector>

using namespace BetterThanNothing;

TEST(MetricsTest, RecordsSingleFrameCountsAndTotals)
{
	Metrics::BeginRecording();
	Metrics::SetFrameTime(16.5f);
	Metrics::SetFps(60.0f);
	Metrics::AddDrawCall(100u);
	Metrics::AddDrawCall(200u);
	Metrics::AddCulledDrawCall();
	Metrics::AddCulledLight();
	Metrics::AddGpuCullDrawCounts(5u, 3u);
	Metrics::SetPointLightCount(42u);
	Metrics::SetCameraCoordinates(1.0f, 2.0f, 3.0f);
	Metrics::EndRecording();

	const RenderMetricsData last = Metrics::GetLastFrameMetrics();
	EXPECT_FLOAT_EQ(last.frameTime, 16.5f);
	EXPECT_EQ(last.fps, 60);
	EXPECT_EQ(last.drawCalls, 7u);
	EXPECT_EQ(last.culledDrawCalls, 4u);
	EXPECT_EQ(last.culledLights, 1u);
	EXPECT_EQ(last.verticesRendered, 300u);
	EXPECT_EQ(last.pointLights, 42u);
	EXPECT_FLOAT_EQ(last.cameraX, 1.0f);
	EXPECT_FLOAT_EQ(last.cameraY, 2.0f);
	EXPECT_FLOAT_EQ(last.cameraZ, 3.0f);
}

TEST(MetricsTest, ConcurrentWritersAndReadersRemainConsistent)
{
	constexpr int kThreads = 4;
	constexpr int kIterations = 2000;

	Metrics::BeginRecording();

	std::vector<std::jthread> threads;
	threads.reserve(kThreads);
	for (int t = 0; t < kThreads; ++t)
	{
		threads.emplace_back([t]() {
			for (int i = 0; i < kIterations; ++i)
			{
				Metrics::AddDrawCall(1u);
				Metrics::AddCulledDrawCall();
				Metrics::AddCulledLight();
				if ((i & 31) == 0)
				{
					Metrics::SetGpuCullStats(10u, 2u, 3u, 5u, 0.5f, 0u);
					Metrics::SetCloudStats(2u, 768u, 64u, true);
					Metrics::SetTessellationStats(100u, 400u, 4u, 2u);
					Metrics::SetPointLightCount(static_cast<uint32_t>(t + i));
					Metrics::SetCameraCoordinates(static_cast<float>(t), 1.0f, static_cast<float>(i));
					(void)Metrics::GetLastFrameMetrics();
				}
			}
		});
	}

	for (auto& thread : threads)
		thread.join();

	Metrics::EndRecording();

	const RenderMetricsData last = Metrics::GetLastFrameMetrics();
	EXPECT_EQ(last.drawCalls, static_cast<uint32_t>(kThreads * kIterations));
	EXPECT_EQ(last.culledDrawCalls, static_cast<uint32_t>(kThreads * kIterations));
	EXPECT_EQ(last.culledLights, static_cast<uint32_t>(kThreads * kIterations));
	EXPECT_EQ(last.verticesRendered, static_cast<uint32_t>(kThreads * kIterations));
}

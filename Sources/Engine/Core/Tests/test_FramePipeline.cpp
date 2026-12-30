#include <Core/FramePipeline.hpp>
#include <atomic>
#include <gtest/gtest.h>
#include <thread>
#include <vector>

using namespace BetterThanNothing;

TEST(FramePipelineTest, TransfersFramesInOrderAndReusesCapacity)
{
	constexpr uint64_t kFrameCount = 500;
	FramePipeline	   pipeline;

	std::vector<uint64_t> received;
	received.reserve(kFrameCount);

	std::jthread consumer([&]() {
		RenderFrameSnapshot consumerSnap;
		while (pipeline.Acquire(consumerSnap))
		{
			received.push_back(consumerSnap.frameNumber);
		}
	});

	RenderFrameSnapshot producerSnap;
	for (uint64_t i = 0; i < kFrameCount; ++i)
	{
		producerSnap.Clear();
		producerSnap.frameNumber = i;
		ASSERT_TRUE(pipeline.Publish(producerSnap));
	}

	pipeline.Stop();
	consumer.join();

	ASSERT_EQ(received.size(), kFrameCount);
	for (uint64_t i = 0; i < kFrameCount; ++i)
		EXPECT_EQ(received[i], i);
}

TEST(FramePipelineTest, StopUnblocksWaitingConsumerAndProducer)
{
	FramePipeline pipeline;

	std::jthread consumer([&]() {
		RenderFrameSnapshot snap;
		EXPECT_FALSE(pipeline.Acquire(snap));
	});

	std::this_thread::sleep_for(std::chrono::milliseconds(10));
	pipeline.Stop();
	consumer.join();

	RenderFrameSnapshot producerSnap;
	EXPECT_FALSE(pipeline.Publish(producerSnap));
}

TEST(FramePipelineTest, StopUnblocksWaitingProducerWhenSlotIsFull)
{
	FramePipeline		pipeline;
	RenderFrameSnapshot first;
	first.frameNumber = 1u;
	ASSERT_TRUE(pipeline.Publish(first));

	std::atomic<bool> producerReturnedFalse{false};
	std::jthread	  producer([&]() {
		 RenderFrameSnapshot second;
		 second.frameNumber = 2u;
		 if (!pipeline.Publish(second))
			 producerReturnedFalse.store(true, std::memory_order_release);
	});

	std::this_thread::sleep_for(std::chrono::milliseconds(10));
	pipeline.Stop();
	producer.join();

	EXPECT_TRUE(producerReturnedFalse.load(std::memory_order_acquire));
}

#include "RenderingDevice_Internals.hpp"
#include "StagingBuffer.hpp"
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(StagingBufferTest, AlignOffsetHandlesCommonAlignments)
{
	EXPECT_EQ(StagingBuffer::AlignOffset(0, 1), 0u);
	EXPECT_EQ(StagingBuffer::AlignOffset(7, 1), 7u);
	EXPECT_EQ(StagingBuffer::AlignOffset(0, 4), 0u);
	EXPECT_EQ(StagingBuffer::AlignOffset(1, 4), 4u);
	EXPECT_EQ(StagingBuffer::AlignOffset(4, 4), 4u);
	EXPECT_EQ(StagingBuffer::AlignOffset(5, 4), 8u);
	EXPECT_EQ(StagingBuffer::AlignOffset(1, 16), 16u);
	EXPECT_EQ(StagingBuffer::AlignOffset(16, 16), 16u);
	EXPECT_EQ(StagingBuffer::AlignOffset(17, 16), 32u);
}

TEST(StagingBufferTest, FitsInCurrentSliceWithoutRollover)
{
	constexpr uint64_t kSliceSize = 32ull * 1024ull * 1024ull;
	const auto		   chunks = StagingBuffer::PlanChunkedUpload(1024, kSliceSize, 2, 0, 128, 4);

	ASSERT_EQ(chunks.size(), 1u);
	EXPECT_EQ(chunks[0].sliceIndex, 0u);
	EXPECT_EQ(chunks[0].srcOffset, 128u);
	EXPECT_EQ(chunks[0].dstOffset, 0u);
	EXPECT_EQ(chunks[0].size, 1024u);
	EXPECT_FALSE(chunks[0].submitAfter);
}

TEST(StagingBufferTest, ChunksOversizedUploadAcrossRingSlices)
{
	constexpr uint64_t kSliceSize = 32ull * 1024ull * 1024ull;
	constexpr uint64_t kTotalSize = 196ull * 1024ull * 1024ull;
	const auto		   chunks = StagingBuffer::PlanChunkedUpload(kTotalSize, kSliceSize, 2, 0, 0, 4);

	// 196 MiB / 32 MiB = 6 full chunks + 1 remainder chunk of 4 MiB
	ASSERT_EQ(chunks.size(), 7u);

	uint64_t expectedDstOffset = 0;
	for (size_t i = 0; i < chunks.size(); ++i)
	{
		EXPECT_EQ(chunks[i].sliceIndex, static_cast<uint32_t>(i % 2));
		EXPECT_EQ(chunks[i].srcOffset, 0u);
		EXPECT_EQ(chunks[i].dstOffset, expectedDstOffset);
		expectedDstOffset += chunks[i].size;

		if (i + 1 < chunks.size())
		{
			EXPECT_EQ(chunks[i].size, kSliceSize);
			EXPECT_TRUE(chunks[i].submitAfter);
		}
		else
		{
			EXPECT_EQ(chunks[i].size, 4ull * 1024ull * 1024ull);
			EXPECT_FALSE(chunks[i].submitAfter);
		}
	}

	EXPECT_EQ(expectedDstOffset, kTotalSize);
}

TEST(StagingBufferTest, RollsOverFromPartiallyFilledSlice)
{
	constexpr uint64_t kSliceSize = 1024;
	const auto		   chunks = StagingBuffer::PlanChunkedUpload(600, kSliceSize, 2, 0, 800, 16);

	ASSERT_EQ(chunks.size(), 2u);
	EXPECT_EQ(chunks[0].sliceIndex, 0u);
	EXPECT_EQ(chunks[0].srcOffset, 800u);
	EXPECT_EQ(chunks[0].dstOffset, 0u);
	EXPECT_EQ(chunks[0].size, 224u);
	EXPECT_TRUE(chunks[0].submitAfter);

	EXPECT_EQ(chunks[1].sliceIndex, 1u);
	EXPECT_EQ(chunks[1].srcOffset, 0u);
	EXPECT_EQ(chunks[1].dstOffset, 224u);
	EXPECT_EQ(chunks[1].size, 376u);
	EXPECT_FALSE(chunks[1].submitAfter);
}

TEST(StagingBufferTest, RingFootprintIsBoundedTo64MiB)
{
	constexpr uint64_t kTotalRingBytes =
		static_cast<uint64_t>(RenderingDeviceInternals::kUploadRingSliceCount) *
		RenderingDeviceInternals::kUploadRingSliceSizeBytes;

	EXPECT_GE(RenderingDeviceInternals::kUploadRingSliceCount, 2u);
	EXPECT_LE(kTotalRingBytes, 64ull * 1024ull * 1024ull);
}

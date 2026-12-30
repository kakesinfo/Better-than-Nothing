#include <RenderingApi/Core/CommandBuffer.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing::RenderingApi;

TEST(CopyBuffer, DefaultsOffsetsToZero)
{
	const VkBufferCopy region = CommandBuffer::MakeBufferCopyRegion(1024);

	EXPECT_EQ(region.size, 1024u);
	EXPECT_EQ(region.srcOffset, 0u);
	EXPECT_EQ(region.dstOffset, 0u);
}

TEST(CopyBuffer, PreservesSrcAndDstOffsets)
{
	const VkBufferCopy region = CommandBuffer::MakeBufferCopyRegion(4096, 128, 65536);

	EXPECT_EQ(region.size, 4096u);
	EXPECT_EQ(region.srcOffset, 128u);
	EXPECT_EQ(region.dstOffset, 65536u);
}

TEST(CopyBuffer, BuildsContiguousChunkedRegions)
{
	constexpr uint64_t kChunkSize = 32ull * 1024ull * 1024ull;
	constexpr uint64_t kTotalSize = 100ull * 1024ull * 1024ull;

	uint64_t dstOffset = 0;
	uint64_t covered = 0;
	while (dstOffset < kTotalSize)
	{
		const uint64_t	   size = std::min(kChunkSize, kTotalSize - dstOffset);
		const VkBufferCopy region = CommandBuffer::MakeBufferCopyRegion(size, 0, dstOffset);
		EXPECT_EQ(region.srcOffset, 0u);
		EXPECT_EQ(region.dstOffset, covered);
		EXPECT_EQ(region.size, size);
		covered += region.size;
		dstOffset += size;
	}

	EXPECT_EQ(covered, kTotalSize);
}

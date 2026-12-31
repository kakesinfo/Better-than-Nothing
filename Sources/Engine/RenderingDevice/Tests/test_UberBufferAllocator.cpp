#include <RenderingDevice/UberBufferAllocator.hpp>
#include <gtest/gtest.h>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace BetterThanNothing;

namespace
{
	constexpr uint64_t kVertexStride = 44u;
}

TEST(UberBufferAllocatorTest, SequentialVertexAndIndexOffsetsMatchStrides)
{
	UberBufferAllocator vbAlloc(kVertexStride, 1024u, static_cast<uint32_t>(std::numeric_limits<int32_t>::max()));
	UberBufferAllocator ibAlloc(sizeof(uint32_t), 2048u);

	const auto v0 = vbAlloc.Allocate(100u);
	EXPECT_TRUE(v0.createdNewChunk);
	EXPECT_EQ(v0.chunkIndex, 0u);
	EXPECT_EQ(v0.elementOffset, 0u);
	EXPECT_EQ(v0.byteOffset, 0u);
	EXPECT_EQ(v0.byteSize, 100u * kVertexStride);
	EXPECT_EQ(v0.newChunkByteSize, 1024u * kVertexStride);

	const auto v1 = vbAlloc.Allocate(250u);
	EXPECT_FALSE(v1.createdNewChunk);
	EXPECT_EQ(v1.chunkIndex, 0u);
	EXPECT_EQ(v1.elementOffset, 100u);
	EXPECT_EQ(v1.byteOffset, 100u * kVertexStride);
	EXPECT_EQ(v1.byteSize, 250u * kVertexStride);

	const auto i0 = ibAlloc.Allocate(300u);
	const auto i1 = ibAlloc.Allocate(600u);
	EXPECT_TRUE(i0.createdNewChunk);
	EXPECT_FALSE(i1.createdNewChunk);
	EXPECT_EQ(i0.elementOffset, 0u);
	EXPECT_EQ(i1.elementOffset, 300u);
	EXPECT_EQ(i1.byteOffset, 300u * sizeof(uint32_t));
	EXPECT_EQ(i1.byteSize, 600u * sizeof(uint32_t));
}

TEST(UberBufferAllocatorTest, OverflowCreatesNewChunkAndFirstFitReusesEarlierSpace)
{
	UberBufferAllocator alloc(sizeof(uint32_t), 100u);

	const auto a = alloc.Allocate(70u); // chunk 0: [0, 70)
	const auto b = alloc.Allocate(50u); // doesn't fit chunk 0 -> chunk 1: [0, 50)
	const auto c = alloc.Allocate(25u); // fits in chunk 0 tail: [70, 95)

	EXPECT_TRUE(a.createdNewChunk);
	EXPECT_EQ(a.chunkIndex, 0u);
	EXPECT_EQ(a.elementOffset, 0u);

	EXPECT_TRUE(b.createdNewChunk);
	EXPECT_EQ(b.chunkIndex, 1u);
	EXPECT_EQ(b.elementOffset, 0u);

	EXPECT_FALSE(c.createdNewChunk);
	EXPECT_EQ(c.chunkIndex, 0u);
	EXPECT_EQ(c.elementOffset, 70u);

	const auto stats = alloc.GetStats();
	EXPECT_EQ(stats.chunkCount, 2u);
	EXPECT_EQ(stats.allocationCount, 3u);
	EXPECT_EQ(stats.usedElements, 145u);
	EXPECT_EQ(stats.capacityElements, 200u);
	EXPECT_EQ(stats.usedBytes, 145u * sizeof(uint32_t));
	EXPECT_EQ(stats.capacityBytes, 200u * sizeof(uint32_t));
}

TEST(UberBufferAllocatorTest, OversizedMeshGetsDedicatedChunk)
{
	UberBufferAllocator alloc(kVertexStride, 64u);

	const auto small = alloc.Allocate(10u);
	const auto huge = alloc.Allocate(512u);

	EXPECT_EQ(small.chunkIndex, 0u);
	EXPECT_TRUE(huge.createdNewChunk);
	EXPECT_EQ(huge.chunkIndex, 1u);
	EXPECT_EQ(huge.elementOffset, 0u);
	EXPECT_EQ(huge.newChunkByteSize, 512u * kVertexStride);
}

TEST(UberBufferAllocatorTest, ResetAndRepeatedSequenceAreDeterministic)
{
	const std::vector<uint32_t> pattern = {17u, 64u, 3u, 128u, 50u, 99u, 1u, 42u};

	UberBufferAllocator alloc(kVertexStride, 128u);
	std::vector<UberBufferAllocator::Allocation> run1;
	std::vector<UberBufferAllocator::Allocation> run2;

	for (const uint32_t count : pattern)
		run1.push_back(alloc.Allocate(count));

	alloc.Reset();
	const auto afterReset = alloc.GetStats();
	EXPECT_EQ(afterReset.chunkCount, 0u);
	EXPECT_EQ(afterReset.allocationCount, 0u);
	EXPECT_EQ(afterReset.usedBytes, 0u);

	for (const uint32_t count : pattern)
		run2.push_back(alloc.Allocate(count));

	ASSERT_EQ(run1.size(), run2.size());
	for (size_t i = 0; i < run1.size(); ++i)
	{
		EXPECT_EQ(run1[i].chunkIndex, run2[i].chunkIndex);
		EXPECT_EQ(run1[i].elementOffset, run2[i].elementOffset);
		EXPECT_EQ(run1[i].byteOffset, run2[i].byteOffset);
		EXPECT_EQ(run1[i].createdNewChunk, run2[i].createdNewChunk);
		EXPECT_EQ(run1[i].newChunkByteSize, run2[i].newChunkByteSize);
	}
}

TEST(UberBufferAllocatorTest, ZeroCountThrowsAndRollbackRestoresState)
{
	UberBufferAllocator alloc(sizeof(uint32_t), 64u);
	EXPECT_THROW((void)alloc.Allocate(0u), std::invalid_argument);

	const auto a = alloc.Allocate(20u);
	EXPECT_TRUE(a.createdNewChunk);
	alloc.RollbackAllocation(a);
	EXPECT_EQ(alloc.GetStats().chunkCount, 0u);
	EXPECT_EQ(alloc.GetStats().allocationCount, 0u);

	const auto b = alloc.Allocate(20u);
	const auto c = alloc.Allocate(10u);
	EXPECT_EQ(c.elementOffset, 20u);
	alloc.RollbackAllocation(c);
	EXPECT_EQ(alloc.GetStats().usedElements, 20u);
	EXPECT_EQ(alloc.GetStats().allocationCount, 1u);
}

TEST(UberBufferAllocatorTest, RespectsMaxElementOffset)
{
	UberBufferAllocator alloc(kVertexStride, 100u, 120u);
	EXPECT_THROW((void)alloc.Allocate(121u), std::overflow_error);

	const auto a = alloc.Allocate(80u);
	const auto b = alloc.Allocate(60u);
	EXPECT_EQ(a.chunkIndex, 0u);
	EXPECT_EQ(b.chunkIndex, 1u);
	EXPECT_EQ(b.elementOffset, 0u);

	UberBufferAllocator exact(kVertexStride, 120u, 120u);
	const auto			full = exact.Allocate(120u);
	EXPECT_TRUE(full.createdNewChunk);
	EXPECT_EQ(full.elementOffset, 0u);
	EXPECT_EQ(full.elementCount, 120u);
}

TEST(UberBufferAllocatorTest, FirstFitRespectsMaxOffsetEvenWhenChunkCapacityIsLarger)
{
	UberBufferAllocator alloc(kVertexStride, 200u, 100u);
	const auto			a = alloc.Allocate(80u);
	const auto			b = alloc.Allocate(30u); // chunk 0 has 120 free, but 80 + 30 > maxElementOffset (100)
	EXPECT_EQ(a.chunkIndex, 0u);
	EXPECT_EQ(b.chunkIndex, 1u);
	EXPECT_EQ(b.elementOffset, 0u);
}

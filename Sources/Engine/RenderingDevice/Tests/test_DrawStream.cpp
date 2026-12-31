#include <Common/JobSystem.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <gtest/gtest.h>

#include <type_traits>
#include <vector>

using namespace BetterThanNothing;

TEST(DrawStreamTest, DrawPacketIsTriviallyCopyableWithPipelineLayoutHandle)
{
	EXPECT_TRUE(std::is_trivially_copyable_v<DrawPacket>);

	DrawPacket packet{};
	packet.pipeline = Handle(7u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
	packet.pipelineLayout = Handle(3u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	EXPECT_TRUE(packet.pipelineLayout.IsValid());
	EXPECT_EQ(packet.pipelineLayout.GetType(), static_cast<uint8_t>(HandleType::PipelineLayout));
	EXPECT_EQ(packet.pipelineLayout.GetId(), 3u);
}

TEST(DrawStreamTest, ParallelBuildMatchesSequentialDeterministically)
{
	constexpr uint32_t kPacketCount = 4096u;
	DrawStream		   seqStream;
	DrawStream		   parStream;
	seqStream.Reset(kPacketCount);
	parStream.Reset(kPacketCount);

	for (uint32_t i = 0; i < kPacketCount; ++i)
	{
		DrawPacket packet{};
		packet.pipeline = Handle((i % 7u) + 1u, 1u, static_cast<uint8_t>(HandleType::Pipeline));
		packet.pipelineLayout = Handle((i % 3u) + 1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
		packet.vertexBuffer = Handle((i % 19u) + 1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
		packet.indexBuffer = Handle((i % 19u) + 1u, 1u, static_cast<uint8_t>(HandleType::Buffer));
		packet.indexCount = 36u;
		packet.descriptorSets[0] = Handle(1u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
		packet.descriptorSets[1] = Handle((i % 11u) + 1u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
		packet.descriptorSetCount = 2u;
		packet.dynamicOffsets[0] = (i % 3u) * 512u;
		packet.dynamicOffsets[1] = (i % 3u) * 256u;
		packet.dynamicOffsetCount = 2u;
		// Intentionally repeat distances to exercise equal-key tie-breaking.
		packet.distanceToCamera = static_cast<float>((i * 37u) % 64u);
		packet.sortBackToFront = ((i % 5u) == 0u);
		packet.SetPushConstant(i, ShaderStageFlags::Vertex);

		seqStream.Draw(packet);
		parStream.Draw(packet);
	}

	JobSystem			 js(4);
	const DrawStreamView seqView = seqStream.Build(nullptr);
	const DrawStreamView parView = parStream.Build(&js);

	std::vector<uint32_t> seqIds;
	std::vector<uint32_t> parIds;
	std::vector<uint32_t> seqOffsets;
	std::vector<uint32_t> parOffsets;
	seqIds.reserve(kPacketCount);
	parIds.reserve(kPacketCount);
	seqOffsets.reserve(kPacketCount * 2u);
	parOffsets.reserve(kPacketCount * 2u);

	for (const DrawPacket& p : seqView)
	{
		uint32_t id = 0u;
		std::memcpy(&id, p.pushConstantData.data(), sizeof(id));
		seqIds.push_back(id);
		EXPECT_EQ(p.dynamicOffsetCount, 2u);
		seqOffsets.push_back(p.dynamicOffsets[0]);
		seqOffsets.push_back(p.dynamicOffsets[1]);
	}
	for (const DrawPacket& p : parView)
	{
		uint32_t id = 0u;
		std::memcpy(&id, p.pushConstantData.data(), sizeof(id));
		parIds.push_back(id);
		EXPECT_EQ(p.dynamicOffsetCount, 2u);
		parOffsets.push_back(p.dynamicOffsets[0]);
		parOffsets.push_back(p.dynamicOffsets[1]);
	}

	ASSERT_EQ(seqIds.size(), kPacketCount);
	EXPECT_EQ(parIds, seqIds);
	EXPECT_EQ(parOffsets, seqOffsets);
}

TEST(DrawStreamTest, DescriptorBindCacheDeduplicatesAndRebindsOnOffsetOrLayoutChange)
{
	const Handle layoutA(1u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	const Handle layoutB(2u, 1u, static_cast<uint8_t>(HandleType::PipelineLayout));
	const Handle set0(10u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));
	const Handle set1(11u, 1u, static_cast<uint8_t>(HandleType::DescriptorSet));

	const std::array<uint32_t, DrawPacket::MaxDynamicOffsets> offsetsA = {256u, 192u, 0u, 0u};
	const std::array<uint32_t, DrawPacket::MaxDynamicOffsets> offsetsB = {512u, 192u, 0u, 0u};
	const std::array<uint32_t, DrawPacket::MaxDynamicOffsets> noOffsets = {};

	DrawStreamDescriptorBindCache cache{};

	EXPECT_TRUE(cache.OnPipelineLayout(layoutA));
	EXPECT_FALSE(cache.OnPipelineLayout(layoutA));

	// Initial bind of set 0 with 2 dynamic offsets, then identical repeat skips.
	EXPECT_TRUE(cache.ShouldBindDescriptorSet(0u, set0, offsetsA, 2u));
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(0u, set0, offsetsA, 2u));

	// Same set handle with changed dynamic offset value must rebind.
	EXPECT_TRUE(cache.ShouldBindDescriptorSet(0u, set0, offsetsB, 2u));
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(0u, set0, offsetsB, 2u));

	// Same set handle with changed dynamic offset count must rebind.
	EXPECT_TRUE(cache.ShouldBindDescriptorSet(0u, set0, noOffsets, 0u));
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(0u, set0, noOffsets, 0u));

	// Invalid handle is ignored without corrupting cached state.
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(0u, Handle{}, offsetsA, 2u));
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(0u, set0, noOffsets, 0u));

	// Set 1 ignores set 0 dynamic offsets.
	EXPECT_TRUE(cache.ShouldBindDescriptorSet(1u, set1, offsetsA, 2u));
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(1u, set1, offsetsB, 2u));
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(1u, set1, noOffsets, 0u));

	// Out-of-range set index is safely rejected.
	EXPECT_FALSE(cache.ShouldBindDescriptorSet(DrawPacket::MaxDescriptorSets, set0, offsetsA, 2u));

	// Pipeline layout change resets cached sets and dynamic offsets.
	EXPECT_TRUE(cache.OnPipelineLayout(layoutB));
	EXPECT_TRUE(cache.ShouldBindDescriptorSet(0u, set0, noOffsets, 0u));
	EXPECT_TRUE(cache.ShouldBindDescriptorSet(1u, set1, noOffsets, 0u));
}

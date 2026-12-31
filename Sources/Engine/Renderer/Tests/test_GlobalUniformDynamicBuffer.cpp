#include <Data/Graphics/GlobalUniformData.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <Renderer/Renderer.hpp>
#include <gtest/gtest.h>

#include <array>

using namespace BetterThanNothing;

TEST(GlobalUniformDynamicBuffer, AlignUniformBufferStrideHandlesAllAlignments)
{
	EXPECT_EQ(Renderer::AlignUniformBufferStride(sizeof(GlobalUniformData), 0u), sizeof(GlobalUniformData));
	EXPECT_EQ(Renderer::AlignUniformBufferStride(sizeof(GlobalUniformData), 1u), sizeof(GlobalUniformData));

	constexpr std::array<size_t, 6> kAlignments = {16u, 32u, 64u, 256u, 512u, 4096u};
	for (const size_t align : kAlignments)
	{
		const size_t globalStride = Renderer::AlignUniformBufferStride(sizeof(GlobalUniformData), align);
		const size_t clipStride = Renderer::AlignUniformBufferStride(sizeof(WaterClipData), align);

		EXPECT_GE(globalStride, sizeof(GlobalUniformData));
		EXPECT_EQ(globalStride % align, 0u);
		EXPECT_LT(globalStride - sizeof(GlobalUniformData), align);

		EXPECT_GE(clipStride, sizeof(WaterClipData));
		EXPECT_EQ(clipStride % align, 0u);
		EXPECT_LT(clipStride - sizeof(WaterClipData), align);
	}
}

TEST(GlobalUniformDynamicBuffer, TripleBufferedSlicesAreNonOverlappingAndAligned)
{
	constexpr uint32_t				kFramesInFlight = 3u;
	constexpr std::array<size_t, 4> kAlignments = {16u, 64u, 256u, 4096u};

	for (const size_t align : kAlignments)
	{
		const size_t globalStride = Renderer::AlignUniformBufferStride(sizeof(GlobalUniformData), align);
		const size_t totalGlobalBytes = static_cast<size_t>(kFramesInFlight) * globalStride;
		for (uint32_t f = 0; f < kFramesInFlight; ++f)
		{
			const size_t offset = static_cast<size_t>(f) * globalStride;
			EXPECT_EQ(offset % align, 0u);
			EXPECT_LE(offset + sizeof(GlobalUniformData), offset + globalStride);
			EXPECT_LE(offset + globalStride, totalGlobalBytes);
		}

		const size_t clipStride = Renderer::AlignUniformBufferStride(sizeof(WaterClipData), align);
		const size_t totalClipBytes = static_cast<size_t>(kFramesInFlight) * clipStride;
		for (uint32_t f = 0; f < kFramesInFlight; ++f)
		{
			const size_t offset = static_cast<size_t>(f) * clipStride;
			EXPECT_EQ(offset % align, 0u);
			EXPECT_LE(offset + sizeof(WaterClipData), offset + clipStride);
			EXPECT_LE(offset + clipStride, totalClipBytes);
		}
	}
}

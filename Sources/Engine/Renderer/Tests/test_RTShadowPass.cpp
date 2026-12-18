#include <gtest/gtest.h>

#include "Passes/RTShadowPass.hpp"
#include "Passes/FfxShadowDenoiser.hpp"

using namespace BetterThanNothing;

TEST(RTShadowPassTest, ComputeDispatchGroupsCoversFullScreen)
{
	const auto [gx0, gy0] = RTShadowPass::ComputeDispatchGroups(0, 0);
	EXPECT_EQ(gx0, 0u);
	EXPECT_EQ(gy0, 0u);

	const auto [gx1, gy1] = RTShadowPass::ComputeDispatchGroups(1920, 1080);
	EXPECT_EQ(gx1, 240u);
	EXPECT_EQ(gy1, 270u);

	const auto [gx2, gy2] = RTShadowPass::ComputeDispatchGroups(1921, 1081);
	EXPECT_EQ(gx2, 241u);
	EXPECT_EQ(gy2, 271u);
}

TEST(FfxShadowDenoiserTest, DispatchGroupsCoverFullScreen)
{
	const auto [prepareX, prepareY] = FfxShadowDenoiser::ComputePrepareDispatchGroups(1921, 1081);
	EXPECT_EQ(prepareX, 61u);
	EXPECT_EQ(prepareY, 68u);

	const auto [filterX, filterY] = FfxShadowDenoiser::ComputeFilterDispatchGroups(1921, 1081);
	EXPECT_EQ(filterX, 241u);
	EXPECT_EQ(filterY, 136u);
}

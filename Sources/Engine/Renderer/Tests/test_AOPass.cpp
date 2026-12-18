#include <gtest/gtest.h>

#include "Passes/AOPass.hpp"

using namespace BetterThanNothing;

TEST(AOPassTest, ResolveEffectiveModeFallsBackToGTAOWhenRayQueryOrTlasUnavailable)
{
	EXPECT_EQ(AOPass::ResolveEffectiveMode(EAOMode::Off, true, true), EAOMode::Off);
	EXPECT_EQ(AOPass::ResolveEffectiveMode(EAOMode::RTAO, true, true), EAOMode::RTAO);
	EXPECT_EQ(AOPass::ResolveEffectiveMode(EAOMode::RTAO, false, true), EAOMode::GTAO);
	EXPECT_EQ(AOPass::ResolveEffectiveMode(EAOMode::RTAO, true, false), EAOMode::GTAO);
	EXPECT_EQ(AOPass::ResolveEffectiveMode(EAOMode::GTAO, true, true), EAOMode::GTAO);
}

TEST(AOPassTest, ComputeDispatchGroupsCoversFullScreen)
{
	const auto [gx0, gy0] = AOPass::ComputeDispatchGroups(0, 0);
	EXPECT_EQ(gx0, 0u);
	EXPECT_EQ(gy0, 0u);

	const auto [gx1, gy1] = AOPass::ComputeDispatchGroups(1920, 1080);
	EXPECT_EQ(gx1, 240u);
	EXPECT_EQ(gy1, 135u);

	const auto [gx2, gy2] = AOPass::ComputeDispatchGroups(1921, 1081);
	EXPECT_EQ(gx2, 241u);
	EXPECT_EQ(gy2, 136u);
}

TEST(AOPassTest, DenoisePushConstantsMatchShaderLayout)
{
	// Must stay in sync with the push_constant block of Shaders/ao/ao_denoise.comp:
	// stepSize, depthSigma, normalSigma, variancePhi, stabilityBias,
	// radianceClipStdK, disocclusionThreshold, historyValid (8 x 4 bytes).
	EXPECT_EQ(sizeof(AODenoisePushConstants), 32u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, stepSize), 0u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, depthSigma), 4u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, normalSigma), 8u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, variancePhi), 12u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, stabilityBias), 16u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, radianceClipStdK), 20u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, disocclusionThreshold), 24u);
	EXPECT_EQ(offsetof(AODenoisePushConstants, historyValid), 28u);

	const AODenoisePushConstants defaults{};
	EXPECT_EQ(defaults.stepSize, 0);
	EXPECT_EQ(defaults.historyValid, 0u);
	EXPECT_GT(defaults.depthSigma, 0.0f);
	EXPECT_GT(defaults.normalSigma, 0.0f);
}

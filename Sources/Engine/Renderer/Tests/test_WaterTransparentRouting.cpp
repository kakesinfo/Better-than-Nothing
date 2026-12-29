#include <Renderer/WaterTransparentRouting.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(WaterTransparentRoutingTest, AboveCameraRoutesOnlyFullySubmergedGeometryBeforeWater)
{
	constexpr float level = -1.6f;
	EXPECT_TRUE(ShouldRenderTransparentBeforeWater({-4.0f, -2.0f}, true, level));
	EXPECT_FALSE(ShouldRenderTransparentBeforeWater({0.0f, 2.0f}, true, level));
	EXPECT_FALSE(ShouldRenderTransparentBeforeWater({-2.0f, 0.0f}, true, level));
	EXPECT_FALSE(ShouldRenderTransparentBeforeWater({-2.0f, level}, true, level));
}

TEST(WaterTransparentRoutingTest, BelowCameraRoutesOnlyFullyAboveGeometryBeforeWater)
{
	constexpr float level = -1.6f;
	EXPECT_TRUE(ShouldRenderTransparentBeforeWater({0.0f, 2.0f}, false, level));
	EXPECT_FALSE(ShouldRenderTransparentBeforeWater({-4.0f, -2.0f}, false, level));
	EXPECT_FALSE(ShouldRenderTransparentBeforeWater({-2.0f, 0.0f}, false, level));
	EXPECT_FALSE(ShouldRenderTransparentBeforeWater({level, 0.0f}, false, level));
}

TEST(WaterTransparentRoutingTest, PartialCompositeCrossfadesCompleteImages)
{
	constexpr float background = 0.2f;
	constexpr float above = 0.8f;
	constexpr float below = 0.4f;
	constexpr float alpha = 0.5f;
	constexpr float coverage = 0.5f;
	constexpr float expected = 0.25f * above + 0.25f * below + 0.5f * background;
	EXPECT_FLOAT_EQ(CompositeWaterImagesChannel(background, above, below, alpha, alpha, coverage), expected);
	EXPECT_FLOAT_EQ(CompositeWaterImagesChannel(background, above, below, 1.0f, 1.0f, coverage), 0.5f * above + 0.5f * below);
	EXPECT_FLOAT_EQ(CompositeWaterImagesChannel(background, above, below, alpha, alpha, 0.0f), alpha * above + (1.0f - alpha) * background);
	EXPECT_FLOAT_EQ(CompositeWaterImagesChannel(background, above, below, alpha, alpha, 1.0f), alpha * below + (1.0f - alpha) * background);
}

TEST(WaterTransparentRoutingTest, BelowTargetCompositeSupportsDistinctAlphas)
{
	constexpr float background = 0.2f;
	constexpr float above = 0.8f;
	constexpr float below = 0.4f;
	constexpr float aboveAlpha = 0.3f;
	constexpr float belowAlpha = 0.6f;
	constexpr float cameraCoverage = 0.25f;
	const float aboveImage = aboveAlpha * above + (1.0f - aboveAlpha) * background;
	const float belowImage = belowAlpha * below + (1.0f - belowAlpha) * background;
	const float expected = cameraCoverage * belowImage + (1.0f - cameraCoverage) * aboveImage;

	EXPECT_FLOAT_EQ(CompositeWaterBelowTargetChannel(background, below, belowAlpha, aboveImage, cameraCoverage), expected);
	EXPECT_FLOAT_EQ(CompositeWaterImagesChannel(background, above, below, aboveAlpha, belowAlpha, cameraCoverage), expected);
	EXPECT_FLOAT_EQ(CompositeWaterBelowTargetChannel(background, below, belowAlpha, aboveImage, 0.0f), aboveImage);
	EXPECT_FLOAT_EQ(CompositeWaterBelowTargetChannel(background, below, belowAlpha, aboveImage, 1.0f), belowImage);
	EXPECT_FLOAT_EQ(CompositeWaterBelowTargetChannel(background, below, 0.0f, aboveImage, 1.0f), background);
}

TEST(WaterTransparentRoutingTest, NearestBelowFragmentIsCompositedOnce)
{
	constexpr float background = 0.2f;
	constexpr float aboveImage = 0.5f;
	constexpr float nearColor = 0.4f;
	constexpr float farColor = 0.9f;
	constexpr float nearAlpha = 0.6f;
	constexpr float farAlpha = 0.8f;
	constexpr float cameraCoverage = 0.25f;
	const float expected = CompositeWaterBelowTargetChannel(background, nearColor, nearAlpha, aboveImage, cameraCoverage);

	// The old direct-to-HDR path applied camera alpha once per overlapping
	// fragment, making the result depend on submission order.
	auto oldDirectBlend = [&](const bool nearFirst) {
		const auto fragment = [&](const float color, const float alpha, const float destination) {
			const float belowImage = alpha * color + (1.0f - alpha) * background;
			return cameraCoverage * belowImage + (1.0f - cameraCoverage) * destination;
		};
		return nearFirst
			? fragment(farColor, farAlpha, fragment(nearColor, nearAlpha, aboveImage))
			: fragment(nearColor, nearAlpha, fragment(farColor, farAlpha, aboveImage));
	};
	EXPECT_NE(oldDirectBlend(true), oldDirectBlend(false));
	EXPECT_NE(expected, oldDirectBlend(true));
	EXPECT_NE(expected, oldDirectBlend(false));
}

TEST(WaterTransparentRoutingTest, TransformedBoundsUseScaledAndTranslatedExtents)
{
	const Matrix4 world = Matrix4::Identity.Translate(0.0f, 5.0f, 0.0f) * Matrix4::Identity.Scale(Vector3(1.0f, 2.0f, 1.0f));
	const WaterBoundsY bounds = ComputeWorldBoundsY(Vector3(-1.0f, -2.0f, -3.0f), Vector3(1.0f, 2.0f, 3.0f), world);
	EXPECT_NEAR(bounds.min, 1.0f, 1e-5f);
	EXPECT_NEAR(bounds.max, 9.0f, 1e-5f);
}

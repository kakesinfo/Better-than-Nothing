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

TEST(WaterTransparentRoutingTest, TransformedBoundsUseScaledAndTranslatedExtents)
{
	const Matrix4 world = Matrix4::Identity.Translate(0.0f, 5.0f, 0.0f) * Matrix4::Identity.Scale(Vector3(1.0f, 2.0f, 1.0f));
	const WaterBoundsY bounds = ComputeWorldBoundsY(Vector3(-1.0f, -2.0f, -3.0f), Vector3(1.0f, 2.0f, 3.0f), world);
	EXPECT_NEAR(bounds.min, 1.0f, 1e-5f);
	EXPECT_NEAR(bounds.max, 9.0f, 1e-5f);
}

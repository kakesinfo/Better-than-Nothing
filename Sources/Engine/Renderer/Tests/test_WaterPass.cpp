#include <gtest/gtest.h>

#include "Passes/WaterPass.hpp"
#include "Passes/WaterReflectionPass.hpp"
#include <Data/Graphics/WaterViewData.hpp>

using namespace BetterThanNothing;

TEST(WaterPassTest, ShouldExecuteRequiresNonEmptyStreamAndValidTargets)
{
	DrawStream	 stream;
	const Handle validHandle(1u, 1u, 1u);
	const Handle invalidHandle{};

	EXPECT_FALSE(WaterPass::ShouldExecute(nullptr, validHandle, validHandle, validHandle));
	EXPECT_FALSE(WaterPass::ShouldExecute(&stream, validHandle, validHandle, validHandle));

	DrawPacket pkt{};
	stream.Draw(pkt);
	EXPECT_TRUE(WaterPass::ShouldExecute(&stream, validHandle, validHandle, validHandle));
	EXPECT_FALSE(WaterPass::ShouldExecute(&stream, invalidHandle, validHandle, validHandle));
	EXPECT_FALSE(WaterPass::ShouldExecute(&stream, validHandle, invalidHandle, validHandle));
	EXPECT_FALSE(WaterPass::ShouldExecute(&stream, validHandle, validHandle, invalidHandle));
}

TEST(WaterPassTest, OffscreenViewsRequireMainWaterButRetainTargetInitialization)
{
	DrawStream mainWater;
	DrawStream offscreen;
	EXPECT_FALSE(ShouldExecuteWaterOffscreenView(true, &mainWater, &offscreen));

	DrawPacket packet{};
	offscreen.Draw(packet);
	EXPECT_FALSE(ShouldExecuteWaterOffscreenView(true, &mainWater, &offscreen));
	mainWater.Draw(packet);
	EXPECT_TRUE(ShouldExecuteWaterOffscreenView(true, &mainWater, &offscreen));

	DrawStream emptyOffscreen;
	EXPECT_TRUE(ShouldExecuteWaterOffscreenView(true, &mainWater, &emptyOffscreen));
	EXPECT_FALSE(ShouldExecuteWaterOffscreenView(false, &mainWater, &offscreen));
	EXPECT_FALSE(ShouldExecuteWaterOffscreenView(true, &mainWater, nullptr));
	EXPECT_FALSE(ShouldExecuteWaterOffscreenView(true, nullptr, &offscreen));
}

TEST(WaterReflectionPassTest, ReflectsCameraAcrossWaterPlane)
{
	constexpr float waterLevel = -1.6f;
	const Vector3 position(1.0f, 3.0f, 5.0f);
	const Vector3 reflected = WaterReflectionPass::ReflectPosition(position, waterLevel);
	EXPECT_FLOAT_EQ(reflected.GetX(), 1.0f);
	EXPECT_FLOAT_EQ(reflected.GetY(), -6.2f);
	EXPECT_FLOAT_EQ(reflected.GetZ(), 5.0f);

	const Vector3 transformed = WaterReflectionPass::ReflectWorld(waterLevel).TransformPoint(position);
	EXPECT_TRUE(transformed.Equals(reflected));
}

TEST(WaterReflectionPassTest, ProjectionFlipRestoresMirroredViewWinding)
{
	const Matrix4 reflectedView = WaterReflectionPass::MakeReflectedView(Matrix4::Identity, -1.6f);
	const Matrix4 reflectionProjection = WaterReflectionPass::MakeReflectionProjection(Matrix4::Identity);
	EXPECT_NEAR(glm::determinant(reflectedView.Value()), -1.0f, 1e-5f);
	EXPECT_NEAR(glm::determinant(reflectionProjection.Value()), -1.0f, 1e-5f);
	EXPECT_NEAR(glm::determinant((reflectionProjection * reflectedView).Value()), 1.0f, 1e-5f);

	const Vector4 point(0.25f, 2.0f, -3.0f, 1.0f);
	const Vector4 regularClip = reflectedView * point;
	const Vector4 flippedClip = reflectionProjection * regularClip;
	EXPECT_FLOAT_EQ(flippedClip.GetX(), -regularClip.GetX());
	EXPECT_FLOAT_EQ(flippedClip.GetY(), regularClip.GetY());
	EXPECT_FLOAT_EQ(flippedClip.GetZ(), regularClip.GetZ());
	EXPECT_FLOAT_EQ(flippedClip.GetW(), regularClip.GetW());
}

TEST(WaterReflectionPassTest, ClipPlanesKeepOppositeWaterHalfSpaces)
{
	constexpr float waterLevel = -1.6f;
	const WaterClipData above = WaterReflectionPass::MakeClipPlane(waterLevel, true);
	const WaterClipData below = WaterReflectionPass::MakeClipPlane(waterLevel, false);
	const Vector4 abovePoint(0.0f, 0.0f, 0.0f, 1.0f);
	const Vector4 belowPoint(0.0f, -3.0f, 0.0f, 1.0f);
	EXPECT_GT(Vector4::Dot(above.plane, abovePoint), 0.0f);
	EXPECT_LT(Vector4::Dot(above.plane, belowPoint), 0.0f);
	EXPECT_LT(Vector4::Dot(below.plane, abovePoint), 0.0f);
	EXPECT_GT(Vector4::Dot(below.plane, belowPoint), 0.0f);
	// Shoreline overlap bias (0.05 m) retains wave troughs/crests near the plane.
	EXPECT_GT(Vector4::Dot(above.plane, Vector4(0.0f, waterLevel - 0.02f, 0.0f, 1.0f)), 0.0f);
	EXPECT_LT(Vector4::Dot(above.plane, Vector4(0.0f, waterLevel - 0.10f, 0.0f, 1.0f)), 0.0f);
	EXPECT_GT(Vector4::Dot(below.plane, Vector4(0.0f, waterLevel + 0.02f, 0.0f, 1.0f)), 0.0f);
	EXPECT_LT(Vector4::Dot(below.plane, Vector4(0.0f, waterLevel + 0.10f, 0.0f, 1.0f)), 0.0f);
	EXPECT_FLOAT_EQ(above.params.GetX(), 1.0f);
	EXPECT_FLOAT_EQ(below.params.GetX(), 1.0f);
}

TEST(WaterReflectionPassTest, WaterViewUniformsHaveStableStd140Layout)
{
	EXPECT_EQ(sizeof(WaterBodyGpu), 32u);
	EXPECT_EQ(sizeof(WaterClipData), 192u);
	EXPECT_EQ(offsetof(WaterClipData, plane), 0u);
	EXPECT_EQ(offsetof(WaterClipData, params), 16u);
	EXPECT_EQ(offsetof(WaterClipData, camera), 32u);
	EXPECT_EQ(offsetof(WaterClipData, bodyCount), 48u);
	EXPECT_EQ(offsetof(WaterClipData, bodies), 64u);
	EXPECT_EQ(sizeof(WaterViewData), 80u);
	EXPECT_EQ(offsetof(WaterViewData, params), 64u);
}

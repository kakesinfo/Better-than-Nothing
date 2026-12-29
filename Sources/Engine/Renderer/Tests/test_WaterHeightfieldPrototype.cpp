#include <Renderer/WaterHeightfieldData.hpp>
#include <Renderer/WaterHeightfieldSimulation.hpp>
#include "Passes/WaterHeightfieldPrototypePass.hpp"
#include <Common/RenderSettings.hpp>
#include <gtest/gtest.h>
#include <cmath>
#include <utility>

using namespace BetterThanNothing;

TEST(WaterHeightfieldPrototypeTest, UniformLayoutAndDefaultsMatchShader)
{
	EXPECT_EQ(sizeof(WaterHeightfieldData), 96u);
	EXPECT_EQ(offsetof(WaterHeightfieldData, grid), 64u);
	EXPECT_EQ(offsetof(WaterHeightfieldData, water), 80u);
	const WaterHeightfieldData data{};
	EXPECT_FLOAT_EQ(data.water.GetZ(), 0.0f);
	EXPECT_FLOAT_EQ(data.grid.GetZ(), 0.0f);
}

TEST(WaterHeightfieldPrototypeTest, MouseCoordinatesMatchFlippedProjectionAndVulkanViewport)
{
	const Vector2 center = WaterHeightfieldMouseToNdc(640.0f, 360.0f, 1280, 720);
	EXPECT_FLOAT_EQ(center.GetX(), 0.0f);
	EXPECT_FLOAT_EQ(center.GetY(), 0.0f);
	const Vector2 topLeft = WaterHeightfieldMouseToNdc(0.0f, 0.0f, 1280, 720);
	EXPECT_FLOAT_EQ(topLeft.GetX(), -1.0f);
	EXPECT_FLOAT_EQ(topLeft.GetY(), -1.0f);
	const Vector2 bottomRight = WaterHeightfieldMouseToNdc(1280.0f, 720.0f, 1280, 720);
	EXPECT_FLOAT_EQ(bottomRight.GetX(), 1.0f);
	EXPECT_FLOAT_EQ(bottomRight.GetY(), 1.0f);
	EXPECT_EQ(WaterHeightfieldMouseToNdc(1.0f, 1.0f, 0, 0), Vector2::Zero);
}

TEST(WaterHeightfieldPrototypeTest, LogicalMouseCoordinatesAreIndependentFromPhysicalPixels)
{
	for (const auto& physical : {std::pair<uint32_t, uint32_t>{1280u, 720u}, {1920u, 1080u}})
	{
		const Vector2 center = WaterHeightfieldMouseToNdc(320.0f, 180.0f, 640u, 360u, physical.first, physical.second);
		EXPECT_EQ(center, Vector2::Zero);
		const Vector2 topLeft = WaterHeightfieldMouseToNdc(0.0f, 0.0f, 640u, 360u, physical.first, physical.second);
		EXPECT_FLOAT_EQ(topLeft.GetX(), -1.0f);
		EXPECT_FLOAT_EQ(topLeft.GetY(), -1.0f);
		const Vector2 bottomRight = WaterHeightfieldMouseToNdc(640.0f, 360.0f, 640u, 360u, physical.first, physical.second);
		EXPECT_FLOAT_EQ(bottomRight.GetX(), 1.0f);
		EXPECT_FLOAT_EQ(bottomRight.GetY(), 1.0f);
	}

	// Before a logical size is published, the physical extent remains a safe fallback.
	EXPECT_EQ(WaterHeightfieldMouseToNdc(640.0f, 360.0f, 0u, 0u, 1280u, 720u), Vector2::Zero);
	// Using physical pixels directly for the same logical center would be wrong.
	const Vector2 wrong = WaterHeightfieldMouseToNdc(320.0f, 180.0f, 1280u, 720u);
	EXPECT_FLOAT_EQ(wrong.GetX(), -0.5f);
	EXPECT_FLOAT_EQ(wrong.GetY(), -0.5f);
}

TEST(WaterHeightfieldPrototypeTest, UnpublishedLogicalSizeUsesPhysicalFallback)
{
	const RenderSettingsData defaults{};
	EXPECT_EQ(defaults.windowLogicalWidth, 0u);
	EXPECT_EQ(defaults.windowLogicalHeight, 0u);

	// A 1920x1080 physical center must not be divided by stale 1280x720 defaults.
	const Vector2 center = WaterHeightfieldMouseToNdc(960.0f, 540.0f,
		defaults.windowLogicalWidth, defaults.windowLogicalHeight, 1920u, 1080u);
	EXPECT_EQ(center, Vector2::Zero);
}

TEST(WaterHeightfieldPrototypeTest, PointerRayHitsWaterPlaneAndRejectsMisses)
{
	// Affine inverse VP: near=(x,10,y), far=(x,-10,y), w=1.
	const float elements[16] = {
		1.0f, 0.0f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.0f, -20.0f, 0.0f, 0.0f,
		0.0f, 10.0f, 0.0f, 1.0f,
	};
	const Matrix4 inverseViewProj = Matrix4::FromColumnMajor(elements);
	Vector2 hit{};
	ASSERT_TRUE(TryIntersectWaterHeightfieldPlane(inverseViewProj, Vector2(0.5f, -0.25f), 0.0f, hit));
	EXPECT_FLOAT_EQ(hit.GetX(), 0.5f);
	EXPECT_FLOAT_EQ(hit.GetY(), -0.25f);
	EXPECT_FALSE(TryIntersectWaterHeightfieldPlane(inverseViewProj, Vector2(0.0f, 0.0f), 20.0f, hit));
	EXPECT_FALSE(TryIntersectWaterHeightfieldPlane(inverseViewProj, Vector2(2.0f, 0.0f), 0.0f, hit));
	EXPECT_FALSE(TryIntersectWaterHeightfieldPlane(Matrix4::Identity, Vector2(0.0f, 0.0f), 0.0f, hit));
}

TEST(WaterHeightfieldPrototypeTest, GridContainsIncludesOnlyTheSnappedFootprint)
{
	const Vector2 origin(-32.0f, -32.0f);
	EXPECT_TRUE(WaterHeightfieldGridContains(origin, 0.5f, WaterHeightfieldSimulation::kCells, Vector2(0.0f, 0.0f)));
	EXPECT_TRUE(WaterHeightfieldGridContains(origin, 0.5f, WaterHeightfieldSimulation::kCells, Vector2(32.0f, 32.0f)));
	EXPECT_FALSE(WaterHeightfieldGridContains(origin, 0.5f, WaterHeightfieldSimulation::kCells, Vector2(32.1f, 0.0f)));
	EXPECT_FALSE(WaterHeightfieldGridContains(origin, 0.5f, WaterHeightfieldSimulation::kCells, Vector2(-32.1f, 0.0f)));
	EXPECT_FALSE(WaterHeightfieldGridContains(origin, 0.0f, WaterHeightfieldSimulation::kCells, Vector2(0.0f, 0.0f)));
}

TEST(WaterHeightfieldPrototypeTest, DisabledPassDoesNotTouchDeviceOrAllocate)
{
	auto& settings = RenderSettings::Get();
	const bool previous = settings.enableWaterHeightfieldPrototype;
	settings.enableWaterHeightfieldPrototype = false;
	WaterHeightfieldPrototypePass pass{};
	RenderPassContext ctx{}; // Null device/resource manager: disabled must return first.
	pass.Execute(ctx);
	EXPECT_FALSE(pass.HasResources());
	settings.enableWaterHeightfieldPrototype = previous;
}

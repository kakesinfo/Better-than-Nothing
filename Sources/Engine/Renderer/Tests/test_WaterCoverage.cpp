#include <Renderer/WaterCoverage.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	WaterSystemComponent MakeSingleBodySystem()
	{
		WaterSystemComponent system{};
		system.bodies.push_back(WaterBodyDescriptor{
			.centerX = 0.0f,
			.centerZ = 0.0f,
			.radiusX = 10.0f,
			.radiusZ = 8.0f,
			.waterLevel = -1.6f,
			.depth = 4.0f,
			.blendMargin = 4.0f,
			.outerRadius = 1.5f,
		});
		system.sampleHeight = [](float, float) { return -5.6f; };
		return system;
	}
}

TEST(WaterCoverageTest, AuthoredBodyHasContinuousPartialSubmersion)
{
	const WaterSystemComponent system = MakeSingleBodySystem();
	constexpr float level = -1.6f;
	const Vector3 above(0.0f, 0.0f, 0.0f);
	const WaterCameraEvaluation aboveResult = EvaluateWaterCameraCoverage(above, 2.5f, level, 1.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(aboveResult.coverage, 0.0f);
	EXPECT_EQ(aboveResult.bodyIndex, 0);

	const Vector3 below(0.0f, -3.0f, 0.0f);
	const WaterCameraEvaluation belowResult = EvaluateWaterCameraCoverage(below, 2.5f, level, 1.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(belowResult.coverage, 1.0f);

	const Vector3 atSurface(0.0f, aboveResult.surfaceY, 0.0f);
	const WaterCameraEvaluation partial = EvaluateWaterCameraCoverage(atSurface, 2.5f, level, 1.0f, 0.35f, &system);
	EXPECT_NEAR(partial.coverage, 0.5f, 1e-5f);
	EXPECT_GT(partial.coverage, 0.0f);
	EXPECT_LT(partial.coverage, 1.0f);
}

TEST(WaterCoverageTest, OutsideBodyAndDryTerrainAreNotUnderwater)
{
	const WaterSystemComponent system = MakeSingleBodySystem();
	const Vector3 outside(30.0f, -3.0f, 0.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(outside, 0.0f, -1.6f, 1.0f, 0.35f, &system).coverage, 0.0f);

	WaterSystemComponent dry = system;
	dry.sampleHeight = [](float, float) { return 0.0f; };
	const Vector3 belowGlobalLevel(0.0f, -3.0f, 0.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(belowGlobalLevel, 0.0f, -1.6f, 1.0f, 0.35f, &dry).coverage, 0.0f);
}

TEST(WaterCoverageTest, EmptyBodiesPreserveWaveAwareInfinitePlaneFallback)
{
	WaterSystemComponent system{};
	system.sampleHeight = [](float, float) { return -5.6f; };
	const Vector3 below(0.0f, -3.0f, 0.0f);
	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(below, 1.0f, -1.6f, 1.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(result.coverage, 1.0f);
	EXPECT_EQ(result.bodyIndex, -1);
}

TEST(WaterCoverageTest, CpuEvaluationIsDeterministicAndCapsBodyCount)
{
	WaterSystemComponent system{};
	system.sampleHeight = [](float, float) { return -5.6f; };
	for (int i = 0; i < 4; ++i)
	{
		system.bodies.push_back(WaterBodyDescriptor{
			.centerX = 1000.0f + static_cast<float>(i), .centerZ = 0.0f,
			.radiusX = 2.0f, .radiusZ = 2.0f, .waterLevel = -1.6f,
			.depth = 4.0f, .blendMargin = 1.0f, .outerRadius = 1.5f,
		});
	}
	system.bodies.push_back(WaterBodyDescriptor{
		.centerX = 0.0f, .centerZ = 0.0f, .radiusX = 10.0f, .radiusZ = 10.0f,
		.waterLevel = -1.6f, .depth = 4.0f, .blendMargin = 1.0f, .outerRadius = 1.5f,
	});
	const Vector3 below(0.0f, -3.0f, 0.0f);
	const WaterCameraEvaluation first = EvaluateWaterCameraCoverage(below, 3.0f, -1.6f, 1.0f, 0.35f, &system);
	const WaterCameraEvaluation second = EvaluateWaterCameraCoverage(below, 3.0f, -1.6f, 1.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(first.coverage, 0.0f); // fifth body is not evaluated
	EXPECT_FLOAT_EQ(first.coverage, second.coverage);
	EXPECT_FLOAT_EQ(first.surfaceY, second.surfaceY);
}

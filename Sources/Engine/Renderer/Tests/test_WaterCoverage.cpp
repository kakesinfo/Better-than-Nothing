#include <Renderer/WaterCoverage.hpp>
#include <Data/Graphics/WaterWaveBank.hpp>
#include <Terrain/TerrainGenerator.hpp>
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>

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

	WaterSystemComponent MakeOverlappingBodiesSystem()
	{
		WaterSystemComponent system{};
		system.sampleHeight = [](float, float) { return -5.6f; };
		system.bodies.push_back(WaterBodyDescriptor{
			.centerX = 0.0f, .centerZ = 0.0f,
			.radiusX = 10.0f, .radiusZ = 10.0f,
			.waterLevel = -5.59f, .depth = 4.0f,
			.blendMargin = 1.0f, .outerRadius = 2.0f,
		});
		system.bodies.push_back(WaterBodyDescriptor{
			.centerX = 0.0f, .centerZ = 0.0f,
			.radiusX = 1.0f, .radiusZ = 1.0f,
			.waterLevel = -1.6f, .depth = 4.0f,
			.blendMargin = 1.0f, .outerRadius = 2.0f,
		});
		return system;
	}

	float ForwardWaveResidual(const float baseX, const float baseZ, const float worldX, const float worldZ,
		const float time, const float waveScale, const float depth)
	{
		const float ampScale = WaterWaves::ShoalingScale(depth, waveScale);
		const WaterWaves::Displacement2D offset = WaterWaves::HorizontalDisplacement(
			baseX, baseZ, time, ampScale, depth, WaterWaves::Lod::Macro);
		return std::hypot(baseX + offset.x - worldX, baseZ + offset.z - worldZ);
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

TEST(WaterCoverageTest, OutsideBodyUsesNaturalDepthFallbackAndDryTerrainIsNotUnderwater)
{
	const WaterSystemComponent system = MakeSingleBodySystem();
	const Vector3 outside(30.0f, -3.0f, 0.0f);
	const WaterCameraEvaluation naturalPond = EvaluateWaterCameraCoverage(outside, 0.0f, -1.6f, 1.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(naturalPond.coverage, 1.0f); // sampleHeight is below the global level here
	EXPECT_EQ(naturalPond.bodyIndex, -1);

	WaterSystemComponent dry = system;
	dry.sampleHeight = [](float, float) { return 0.0f; };
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(outside, 0.0f, -1.6f, 1.0f, 0.35f, &dry).coverage, 0.0f);
	const Vector3 belowGlobalLevel(0.0f, -3.0f, 0.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(belowGlobalLevel, 0.0f, -1.6f, 1.0f, 0.35f, &dry).coverage, 0.0f);
}

TEST(WaterCoverageTest, AuthoredBodyBoundaryBlendsIntoNaturalFallbackWithoutDip)
{
	const WaterSystemComponent system = MakeSingleBodySystem();
	for (const float x : {0.0f, 10.0f, 14.0f, 15.0f, 16.0f, 30.0f})
	{
		const Vector3 below(x, -3.0f, 0.0f);
		const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(below, 0.0f, -1.6f, 1.0f, 0.35f, &system);
		EXPECT_NEAR(result.coverage, 1.0f, 1e-5f) << "x=" << x;
	}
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

TEST(WaterCoverageTest, NaturalPondOutsideAuthoredBodiesUsesTerrainDepthFallback)
{
	const TerrainConfig config = TerrainConfig::CreateSponzaLandscapeDefaults();
	const TerrainGenerator generator(config);
	WaterSystemComponent system{};
	for (const TerrainWaterBasin& basin : config.waterBasins)
	{
		const float minRadius = std::max(std::min(basin.radiusX, basin.radiusZ), 1.0f);
		system.bodies.push_back(WaterBodyDescriptor{
			.centerX = basin.centerX, .centerZ = basin.centerZ,
			.radiusX = basin.radiusX, .radiusZ = basin.radiusZ,
			.waterLevel = config.waterLevel, .depth = basin.depth,
			.blendMargin = basin.blendMargin,
			.outerRadius = 1.0f + basin.blendMargin / minRadius,
		});
	}
	system.sampleHeight = [&generator](float x, float z) { return generator.SampleHeight(x, z); };
	system.sampleWaterDepth = [&generator](float x, float z) { return generator.SampleWaterDepth(x, z); };

	// Real terrain sample: analytic bed -2.48066m, global level -1.60m, outside every
	// authored ellipse. This natural pond must not be masked out.
	const Vector3 above(-5.0f, 0.0f, 29.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(above, 0.0f, config.waterLevel, 1.0f, 0.35f, &system).coverage, 0.0f);
	const Vector3 below(-5.0f, -2.2f, 29.0f);
	const WaterCameraEvaluation underwater = EvaluateWaterCameraCoverage(below, 0.0f, config.waterLevel, 1.0f, 0.35f, &system);
	EXPECT_GT(underwater.coverage, 0.99f);
	EXPECT_EQ(underwater.bodyIndex, -1);

	// The Sponza plateau is dry even when the camera Y is below the global level.
	const Vector3 dryBelow(0.0f, -3.0f, 0.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(dryBelow, 0.0f, config.waterLevel, 1.0f, 0.35f, &system).coverage, 0.0f);
}

TEST(WaterCoverageTest, RenderedDepthMatchesWaterMeshTriangleInterpolation)
{
	const TerrainConfig config = TerrainConfig::CreateSponzaLandscapeDefaults();
	const TerrainGenerator generator(config);
	const float step = config.chunkSize / static_cast<float>(config.quadsPerChunk);

	auto expectMeshDepth = [&](const float x, const float z) {
		const float x0 = std::floor(x / step) * step;
		const float z0 = std::floor(z / step) * step;
		const float u = (x - x0) / step;
		const float v = (z - z0) / step;
		auto depth = [&](const float cx, const float cz) {
			return std::max(config.waterLevel - generator.SampleHeight(cx, cz), 0.0f);
		};
		const float d00 = depth(x0, z0);
		const float d10 = depth(x0 + step, z0);
		const float d01 = depth(x0, z0 + step);
		const float d11 = depth(x0 + step, z0 + step);
		const float expected = u + v <= 1.0f
			? d00 * (1.0f - u - v) + d01 * v + d10 * u
			: d10 * (1.0f - v) + d01 * (1.0f - u) + d11 * (u + v - 1.0f);
		EXPECT_NEAR(generator.SampleWaterDepth(x, z), expected, 1e-5f) << "x=" << x << " z=" << z;
	};

	// Both triangles of a natural-pond cell, plus a dry plateau cell whose
	// corner depths must be clamped before interpolation.
	expectMeshDepth(-4.75f, 29.25f);
	expectMeshDepth(-4.25f, 29.75f);
	expectMeshDepth(0.25f, 0.25f);
	expectMeshDepth(0.75f, 0.75f);
}

TEST(WaterCoverageTest, RenderedDepthSamplerTakesPrecedenceOverAnalyticHeight)
{
	WaterSystemComponent system{};
	system.sampleHeight = [](float, float) { return -100.0f; }; // analytically wet
	system.sampleWaterDepth = [](float, float) { return 0.0f; }; // rendered dry
	const Vector3 below(0.0f, -3.0f, 0.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(below, 0.0f, -1.6f, 0.0f, 0.35f, &system).coverage, 0.0f);

	system.sampleHeight = [](float, float) { return 0.0f; }; // analytically dry
	system.sampleWaterDepth = [](float, float) { return 4.0f; }; // rendered wet
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(below, 0.0f, -1.6f, 0.0f, 0.35f, &system).coverage, 1.0f);
}

TEST(WaterCoverageTest, MissingSamplersUseAuthoredDepthWithoutGlobalOcean)
{
	WaterSystemComponent system{};
	system.bodies.push_back(WaterBodyDescriptor{
		.centerX = 0.0f, .centerZ = 0.0f,
		.radiusX = 10.0f, .radiusZ = 10.0f,
		.waterLevel = -1.6f, .depth = 0.5f,
		.blendMargin = 1.0f, .outerRadius = 1.5f,
	});
	const Vector3 inside(0.0f, -2.0f, 0.0f);
	const WaterCameraEvaluation authored = EvaluateWaterCameraCoverage(inside, 0.0f, -1.6f, 0.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(authored.coverage, 1.0f);
	EXPECT_EQ(authored.bodyIndex, 0);
	EXPECT_FLOAT_EQ(authored.staticDepth, 0.5f);

	const Vector3 outside(30.0f, -2.0f, 0.0f);
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(outside, 0.0f, -1.6f, 0.0f, 0.35f, &system).coverage, 0.0f);
	const WaterSystemComponent empty{};
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(inside, 0.0f, -1.6f, 0.0f, 0.35f, &empty).coverage, 0.0f);
	// Only a complete absence of water-system information keeps the legacy plane.
	EXPECT_FLOAT_EQ(EvaluateWaterCameraCoverage(inside, 0.0f, -1.6f, 0.0f, 0.35f, nullptr).coverage, 1.0f);
}

TEST(WaterCoverageTest, DominantBodySuppliesLocalLevelAtCrossover)
{
	const WaterSystemComponent system = MakeOverlappingBodiesSystem();
	const Vector3 below(1.5f, -10.0f, 0.0f);
	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(below, 0.0f, -1.6f, 0.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(result.coverage, 0.5f);
	EXPECT_EQ(result.bodyIndex, 1);
	EXPECT_FLOAT_EQ(result.surfaceY, -1.6f);
	EXPECT_FLOAT_EQ(result.staticDepth, 4.0f);
}

TEST(WaterCoverageTest, CoverageRemainsContinuousWhenDominantBodyChanges)
{
	const WaterSystemComponent system = MakeOverlappingBodiesSystem();
	float previousCoverage = 0.0f;
	for (int step = 0; step <= 600; ++step)
	{
		const float x = static_cast<float>(step) * 0.005f;
		const Vector3 below(x, -10.0f, 0.0f);
		const float coverage = EvaluateWaterCameraCoverage(below, 0.0f, -1.6f, 0.0f, 0.35f, &system).coverage;
		if (step > 0)
			EXPECT_NEAR(coverage, previousCoverage, 0.02f) << "x=" << x;
		previousCoverage = coverage;
	}
}

TEST(WaterCoverageTest, CameraCoverageInvertsHorizontalWaveDisplacement)
{
	WaterSystemComponent system{};
	auto depthAt = [](const float x, const float z) {
		return std::clamp(1.5f + 1.5f * x + 0.4f * z, 0.05f, 4.0f);
	};
	system.sampleWaterDepth = depthAt;

	constexpr float baseX = 0.35f;
	constexpr float baseZ = -0.2f;
	constexpr float time = 1.3f;
	constexpr float waveScale = 0.8f;
	const float expectedDepth = depthAt(baseX, baseZ);
	const float ampScale = WaterWaves::ShoalingScale(expectedDepth, waveScale);
	const WaterWaves::Displacement2D offset = WaterWaves::HorizontalDisplacement(
		baseX, baseZ, time, ampScale, expectedDepth, WaterWaves::Lod::Macro);
	const float expectedSurfaceY = WaterWaves::Height(
		baseX, baseZ, time, ampScale, expectedDepth, WaterWaves::Lod::Macro);
	const Vector3 camera(baseX + offset.x, expectedSurfaceY - 0.5f, baseZ + offset.z);

	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(camera, time, 0.0f, waveScale, 0.35f, &system);
	EXPECT_GT(result.coverage, 0.99f);
	EXPECT_EQ(result.bodyIndex, -1);
	EXPECT_NEAR(result.staticDepth, expectedDepth, 0.03f);
	EXPECT_NEAR(result.surfaceY, expectedSurfaceY, 0.03f);
	const float residual = ForwardWaveResidual(result.baseX, result.baseZ, camera.GetX(), camera.GetZ(), time, waveScale, depthAt(result.baseX, result.baseZ));
	EXPECT_LT(residual, 0.01f);
	EXPECT_NEAR(result.inversionResidual, residual, 1e-4f);
}

TEST(WaterCoverageTest, WaveInversionRetainsLowResidualIterateInOscillatingCase)
{
	WaterSystemComponent system{};
	auto depthAt = [](const float x, const float z) {
		return std::clamp(1.5f + 1.5f * x + 0.4f * z, 0.05f, 4.0f);
	};
	system.sampleWaterDepth = depthAt;
	constexpr float worldX = -0.3497f;
	const float worldZ = -0.5476f;
	constexpr float time = 19.695f;
	constexpr float waveScale = 1.0f;
	const Vector3 camera(worldX, -1.0f, worldZ);

	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(camera, time, 0.0f, waveScale, 0.35f, &system);
	const float residual = ForwardWaveResidual(result.baseX, result.baseZ, worldX, worldZ, time, waveScale, depthAt(result.baseX, result.baseZ));
	EXPECT_LT(residual, 0.05f);
	EXPECT_NEAR(result.inversionResidual, residual, 1e-4f);
}

TEST(WaterCoverageTest, WaveInversionKeepsBestIterateWhenIdentityIsWorse)
{
	WaterSystemComponent system{};
	auto depthAt = [](const float x, const float z) {
		return std::clamp(1.5f + 1.5f * x + 0.4f * z, 0.05f, 4.0f);
	};
	system.sampleWaterDepth = depthAt;
	constexpr float worldX = -0.75f;
	constexpr float worldZ = 0.25f;
	constexpr float time = 22.9f;
	constexpr float waveScale = 2.5f;
	const Vector3 camera(worldX, -1.0f, worldZ);

	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(camera, time, 0.0f, waveScale, 0.35f, &system);
	const float identityResidual = ForwardWaveResidual(worldX, worldZ, worldX, worldZ, time, waveScale, depthAt(worldX, worldZ));
	const float resultResidual = ForwardWaveResidual(result.baseX, result.baseZ, worldX, worldZ, time, waveScale, depthAt(result.baseX, result.baseZ));
	ASSERT_GT(identityResidual, 0.5f); // Distinguishes this case from an already-accurate identity fallback.
	EXPECT_LT(resultResidual, 0.2f);
	EXPECT_LT(resultResidual, identityResidual * 0.5f);
	EXPECT_NEAR(result.inversionResidual, resultResidual, 1e-4f);
}

TEST(WaterCoverageTest, WaveInversionStaysAccurateAtLargeTime)
{
	WaterSystemComponent system{};
	auto depthAt = [](const float x, const float z) {
		return std::clamp(1.5f + 1.5f * x + 0.4f * z, 0.05f, 4.0f);
	};
	system.sampleWaterDepth = depthAt;
	constexpr float worldX = 0.15f;
	constexpr float worldZ = -0.35f;
	constexpr float time = 1000.0f;
	constexpr float waveScale = 1.0f;
	const Vector3 camera(worldX, -1.0f, worldZ);

	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(camera, time, 0.0f, waveScale, 0.35f, &system);
	const float residual = ForwardWaveResidual(result.baseX, result.baseZ, worldX, worldZ, time, waveScale, depthAt(result.baseX, result.baseZ));
	EXPECT_LT(residual, 0.01f);
	EXPECT_NEAR(result.inversionResidual, residual, 1e-4f);
}

TEST(WaterCoverageTest, WaveInversionUsesIdentityIncludingFiniteDifferenceJacobian)
{
	WaterSystemComponent system{};
	auto depthAt = [](const float x, const float z) {
		return std::clamp(1.5f + 1.5f * x + 0.4f * z, 0.05f, 4.0f);
	};
	system.sampleWaterDepth = depthAt;
	// Known root found by independent solver comparison: the correct Jacobian
	// converges below 0.001m; adding identity twice leaves the 0.0649m world residual.
	constexpr float worldX = 0.16703176f;
	constexpr float worldZ = -0.96321905f;
	constexpr float time = 17.44413567f;
	constexpr float waveScale = 0.76385283f;
	const Vector3 camera(worldX, -1.0f, worldZ);

	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(camera, time, 0.0f, waveScale, 0.35f, &system);
	const float residual = ForwardWaveResidual(result.baseX, result.baseZ, worldX, worldZ, time, waveScale, depthAt(result.baseX, result.baseZ));
	EXPECT_LT(residual, 0.01f);
	EXPECT_NEAR(result.inversionResidual, residual, 1e-4f);
}

TEST(WaterCoverageTest, AuthoredBodyWithoutSamplerAlsoInvertsWaveDisplacement)
{
	WaterSystemComponent system{};
	system.bodies.push_back(WaterBodyDescriptor{
		.centerX = 0.0f, .centerZ = 0.0f,
		.radiusX = 10.0f, .radiusZ = 10.0f,
		.waterLevel = 0.0f, .depth = 2.0f,
		.blendMargin = 1.0f, .outerRadius = 1.5f,
	});
	constexpr float baseX = 0.2f;
	constexpr float baseZ = 0.1f;
	constexpr float time = 2.0f;
	constexpr float waveScale = 1.0f;
	constexpr float depth = 2.0f;
	const float ampScale = WaterWaves::ShoalingScale(depth, waveScale);
	const WaterWaves::Displacement2D offset = WaterWaves::HorizontalDisplacement(
		baseX, baseZ, time, ampScale, depth, WaterWaves::Lod::Macro);
	const float expectedSurfaceY = WaterWaves::Height(baseX, baseZ, time, ampScale, depth, WaterWaves::Lod::Macro);
	const float worldX = baseX + offset.x;
	const float worldZ = baseZ + offset.z;
	const Vector3 camera(worldX, expectedSurfaceY - 0.5f, worldZ);

	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(camera, time, 0.0f, waveScale, 0.35f, &system);
	EXPECT_GT(result.coverage, 0.99f);
	EXPECT_EQ(result.bodyIndex, 0);
	EXPECT_FLOAT_EQ(result.staticDepth, depth);
	EXPECT_NEAR(result.surfaceY, expectedSurfaceY, 0.03f);
	const float residual = ForwardWaveResidual(result.baseX, result.baseZ, worldX, worldZ, time, waveScale, depth);
	EXPECT_LT(residual, 0.05f);
	EXPECT_NEAR(result.inversionResidual, residual, 1e-4f);
}

TEST(WaterCoverageTest, CpuEvaluationIsDeterministicAndCapsBodyCount)
{
	WaterSystemComponent system{};
	system.sampleHeight = [](float, float) { return 0.0f; }; // dry for the -1.6m fallback
	for (int i = 0; i < 4; ++i)
	{
		system.bodies.push_back(WaterBodyDescriptor{
			.centerX = 1000.0f + static_cast<float>(i), .centerZ = 0.0f,
			.radiusX = 2.0f, .radiusZ = 2.0f, .waterLevel = 2.0f,
			.depth = 4.0f, .blendMargin = 1.0f, .outerRadius = 1.5f,
		});
	}
	system.bodies.push_back(WaterBodyDescriptor{
		.centerX = 0.0f, .centerZ = 0.0f, .radiusX = 10.0f, .radiusZ = 10.0f,
		.waterLevel = 2.0f, .depth = 4.0f, .blendMargin = 1.0f, .outerRadius = 1.5f,
	});
	const Vector3 below(0.0f, 1.0f, 0.0f); // submerged only for the higher authored level
	const WaterCameraEvaluation first = EvaluateWaterCameraCoverage(below, 3.0f, -1.6f, 1.0f, 0.35f, &system);
	const WaterCameraEvaluation second = EvaluateWaterCameraCoverage(below, 3.0f, -1.6f, 1.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(first.coverage, 0.0f); // fifth body is not evaluated
	EXPECT_FLOAT_EQ(first.coverage, second.coverage);
	EXPECT_FLOAT_EQ(first.surfaceY, second.surfaceY);
}

TEST(WaterCoverageTest, DryAuthoredBodyDoesNotSuppressNaturalPondFallback)
{
	WaterSystemComponent system{};
	system.sampleHeight = [](float, float) { return -3.0f; };
	system.bodies.push_back(WaterBodyDescriptor{
		.centerX = 0.0f, .centerZ = 0.0f,
		.radiusX = 10.0f, .radiusZ = 10.0f,
		.waterLevel = -4.0f, // Below terrainHeight (-3.0): this authored body is dry.
		.depth = 4.0f,
		.blendMargin = 2.0f,
		.outerRadius = 1.2f,
	});
	// Global water level (-1.6) is above the bed (-3.0), so the natural pond must remain wet.
	const Vector3 below(0.0f, -2.5f, 0.0f);
	const WaterCameraEvaluation result = EvaluateWaterCameraCoverage(below, 0.0f, -1.6f, 0.0f, 0.35f, &system);
	EXPECT_FLOAT_EQ(result.coverage, 1.0f);
	EXPECT_EQ(result.bodyIndex, -1);
}

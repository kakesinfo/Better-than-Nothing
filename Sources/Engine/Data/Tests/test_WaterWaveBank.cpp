#include <Data/Graphics/WaterWaveBank.hpp>
#include <gtest/gtest.h>
#include <cmath>

using namespace BetterThanNothing;

TEST(WaterWaveBankTest, SharedTableIsDeterministicAndBounded)
{
	EXPECT_EQ(WaterWaves::kWaves.size(), 12u);
	EXPECT_FLOAT_EQ(WaterWaves::kWaves.front().wavelength, 12.433668334f);
	EXPECT_FLOAT_EQ(WaterWaves::kWaves.back().wavelength, 2.318461974f);

	std::size_t macroCount = 0;
	float totalSteepness = 0.0f;
	for (const auto& wave : WaterWaves::kWaves)
	{
		EXPECT_GT(wave.wavelength, 0.0f);
		EXPECT_GT(wave.steepness, 0.0f);
		EXPECT_NEAR(std::hypot(wave.directionX, wave.directionZ), 1.0f, 1e-6f);
		macroCount += WaterWaves::IsMacro(wave) ? 1u : 0u;
		totalSteepness += wave.steepness;
	}
	EXPECT_EQ(macroCount, 8u);
	EXPECT_NEAR(totalSteepness, 0.26962362f, 1e-6f);
}

TEST(WaterWaveBankTest, CpuHeightMatchesIndependentDeepWaterEvaluation)
{
	// Expected values calculated independently from WaterWaveTable.inc at
	// x=3.2, z=-4.1, t=2.5, ampScale=0.8, depth=3. Breaking is zero here.
	EXPECT_NEAR(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::All), -0.03997558f, 1e-6f);
	EXPECT_NEAR(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Macro), -0.04058037f, 1e-6f);
	EXPECT_NEAR(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Micro), 0.00060479f, 1e-6f);
}

TEST(WaterWaveBankTest, CpuHorizontalDisplacementMatchesIndependentDeepWaterEvaluation)
{
	// Independent evaluation of WaterWaveTable.inc at the same point as the
	// height test: x=3.2, z=-4.1, t=2.5, ampScale=0.8, depth=3.
	const WaterWaves::Displacement2D all = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::All);
	EXPECT_NEAR(all.x, 0.01866287f, 1e-6f);
	EXPECT_NEAR(all.z, -0.00425537f, 1e-6f);
	const WaterWaves::Displacement2D macro = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Macro);
	EXPECT_NEAR(macro.x, 0.01939952f, 1e-6f);
	EXPECT_NEAR(macro.z, -0.00033929f, 1e-6f);
	const WaterWaves::Displacement2D micro = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Micro);
	EXPECT_NEAR(micro.x, -0.00073665f, 1e-6f);
	EXPECT_NEAR(micro.z, -0.00391609f, 1e-6f);
}

TEST(WaterWaveBankTest, DepthBelowShoalingStartDoesNotInventWaveAmplitude)
{
	for (const float depth : {0.0f, 0.01f, 0.03f})
	{
		SCOPED_TRACE(depth);
		const float ampScale = WaterWaves::ShoalingScale(depth, 1.0f);
		EXPECT_FLOAT_EQ(ampScale, 0.0f);
		EXPECT_FLOAT_EQ(WaterWaves::Height(3.2f, -4.1f, 2.5f, ampScale, depth), 0.0f);
		const WaterWaves::Displacement2D offset = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, ampScale, depth);
		EXPECT_FLOAT_EQ(offset.x, 0.0f);
		EXPECT_FLOAT_EQ(offset.z, 0.0f);
		EXPECT_TRUE(std::isfinite(WaterWaves::PhaseSpeed(WaterWaves::Pi() * 2.0f / 4.0f, depth)));
	}
}

TEST(WaterWaveBankTest, ShorelineAttenuationRemainsExactlyZero)
{
	EXPECT_FLOAT_EQ(WaterWaves::ShoalingScale(0.0f, 1.0f), 0.0f);
	EXPECT_FLOAT_EQ(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.0f, 3.0f), 0.0f);
	const WaterWaves::Displacement2D offset = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.0f, 3.0f);
	EXPECT_FLOAT_EQ(offset.x, 0.0f);
	EXPECT_FLOAT_EQ(offset.z, 0.0f);
}

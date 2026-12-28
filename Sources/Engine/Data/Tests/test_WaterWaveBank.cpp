#include <Data/Graphics/WaterWaveBank.hpp>
#include <gtest/gtest.h>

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

TEST(WaterWaveBankTest, ShorelineAttenuationRemainsExactlyZero)
{
	EXPECT_FLOAT_EQ(WaterWaves::ShoalingScale(0.0f, 1.0f), 0.0f);
	EXPECT_FLOAT_EQ(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.0f, 3.0f), 0.0f);
}

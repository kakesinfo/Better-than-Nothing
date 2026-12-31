#include <Data/Graphics/WaterWaveBank.hpp>
#include <gtest/gtest.h>
#include <algorithm>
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
	EXPECT_NEAR(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::All), -0.02407214f, 1e-6f);
	EXPECT_NEAR(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Macro), -0.02467834f, 1e-6f);
	EXPECT_NEAR(WaterWaves::Height(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Micro), 0.00060620f, 1e-6f);
}

TEST(WaterWaveBankTest, CpuHorizontalDisplacementMatchesIndependentDeepWaterEvaluation)
{
	// Independent evaluation of WaterWaveTable.inc at the same point as the
	// height test: x=3.2, z=-4.1, t=2.5, ampScale=0.8, depth=3.
	const WaterWaves::Displacement2D all = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::All);
	EXPECT_NEAR(all.x, 0.02225084f, 1e-6f);
	EXPECT_NEAR(all.z, -0.00333048f, 1e-6f);
	const WaterWaves::Displacement2D macro = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Macro);
	EXPECT_NEAR(macro.x, 0.02298725f, 1e-6f);
	EXPECT_NEAR(macro.z, 0.00058486f, 1e-6f);
	const WaterWaves::Displacement2D micro = WaterWaves::HorizontalDisplacement(3.2f, -4.1f, 2.5f, 0.8f, 3.0f, WaterWaves::Lod::Micro);
	EXPECT_NEAR(micro.x, -0.00073641f, 1e-6f);
	EXPECT_NEAR(micro.z, -0.00391534f, 1e-6f);
}

TEST(WaterWaveBankTest, PhaseHasNoSecularDepthGradient)
{
	for (const auto& wave : WaterWaves::kWaves)
	{
		const float shallow = WaterWaves::Phase(wave, 3.2f, -4.1f, 1000.0f, 0.4f);
		const float deep = WaterWaves::Phase(wave, 3.2f, -4.1f, 1000.0f, 3.5f);
		EXPECT_FLOAT_EQ(shallow, deep);
	}
}

TEST(WaterWaveBankTest, BreakingFactorMatchesPreviousEffectiveModel)
{
	for (const float depth : {0.0f, 0.1f, 0.35f, 0.6f, 1.0f, 2.4f, 3.0f})
	{
		for (const float ampScale : {0.0f, 0.1f, 0.35f, 0.5f, 1.0f, 1.3f, 2.0f, 2.5f, 5.0f})
		{
			const float steepness = 0.27f * std::max(ampScale, 0.0f);
			const float iribarren = 0.08f / std::sqrt(std::max(steepness, 0.01f));
			const float breaking = WaterWaves::Smoothstep(0.35f, 0.70f, steepness)
				* (1.0f - WaterWaves::Smoothstep(0.60f, 2.40f, std::max(depth, 0.0f)));
			const float plunging = WaterWaves::Smoothstep(0.50f, 1.50f, iribarren);
			const float previous = std::clamp(breaking * (0.65f + 0.35f * plunging), 0.0f, 1.0f);
			EXPECT_FLOAT_EQ(WaterWaves::BreakingFactor(depth, ampScale), previous);
			if (breaking > 0.0f)
				EXPECT_FLOAT_EQ(plunging, 0.0f);
		}
	}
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

TEST(WaterWaveBankTest, RotateWaveDirectionAlignsDefaultDominantAndPreservesLength)
{
	float rx = 0.0f;
	float rz = 0.0f;
	WaterWaves::RotateWaveDirection(
		WaterWaves::kDefaultDominantDirectionX,
		WaterWaves::kDefaultDominantDirectionZ,
		WaterWaves::kDefaultDominantDirectionX,
		WaterWaves::kDefaultDominantDirectionZ,
		rx,
		rz);
	EXPECT_NEAR(rx, WaterWaves::kDefaultDominantDirectionX, 1e-5f);
	EXPECT_NEAR(rz, WaterWaves::kDefaultDominantDirectionZ, 1e-5f);

	// Rotating default dominant direction onto +X must yield (1, 0).
	WaterWaves::RotateWaveDirection(
		WaterWaves::kDefaultDominantDirectionX,
		WaterWaves::kDefaultDominantDirectionZ,
		1.0f,
		0.0f,
		rx,
		rz);
	EXPECT_NEAR(rx, 1.0f, 1e-5f);
	EXPECT_NEAR(rz, 0.0f, 1e-5f);

	// Rotation preserves unit length for arbitrary waves.
	WaterWaves::RotateWaveDirection(WaterWaves::kWaves[0].directionX, WaterWaves::kWaves[0].directionZ, -0.6f, 0.8f, rx, rz);
	EXPECT_NEAR(std::hypot(rx, rz), 1.0f, 1e-5f);
}

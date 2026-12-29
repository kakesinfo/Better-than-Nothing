#include <Renderer/RenderSettings.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(RenderSettingsTest, ReturnsSameSingletonInstanceWithExpectedDefaults)
{
	RenderSettingsData& a = RenderSettings::Get();
	RenderSettingsData& b = RenderSettings::Get();
	EXPECT_EQ(&a, &b);

	EXPECT_EQ(a.debugView, EDebugViewMode::Final);
	EXPECT_EQ(a.toneMapMode, EToneMapMode::AgX);
	EXPECT_EQ(a.aoMode, EAOMode::RTAO);
	EXPECT_TRUE(a.enableTAA);
	EXPECT_TRUE(a.enableRTShadows);
	EXPECT_FALSE(a.enableRTLightShadows);
	EXPECT_TRUE(a.enableScreenSpaceShadows);
	EXPECT_TRUE(a.enableClouds);
	EXPECT_TRUE(a.enableProceduralGrass);
	EXPECT_FLOAT_EQ(a.irradianceIntensity, 1.0f);
	EXPECT_FLOAT_EQ(a.grassWindStrength, 1.0f);
	EXPECT_FLOAT_EQ(a.grassWindSpeed, 1.0f);
	EXPECT_FLOAT_EQ(a.waterWaveScale, 1.0f);
	EXPECT_FLOAT_EQ(a.waterFoamIntensity, 1.0f);
	EXPECT_TRUE(a.enableWaterPlanarReflection);
	EXPECT_FLOAT_EQ(a.waterPlanarReflectionStrength, 1.0f);
	EXPECT_TRUE(a.enableWaterRefractionTarget);
	EXPECT_FLOAT_EQ(a.waterRefractionTargetStrength, 1.0f);
	EXPECT_FLOAT_EQ(a.waterFoamPersistence, 0.85f);
	EXPECT_FLOAT_EQ(a.waterFoamLifetime, 2.5f);
	EXPECT_FLOAT_EQ(a.waterSubmersionBlendWidth, 0.35f);
	EXPECT_FLOAT_EQ(a.cloudDensity, 1.0f);
	EXPECT_EQ(a.targetFps, 0);
}

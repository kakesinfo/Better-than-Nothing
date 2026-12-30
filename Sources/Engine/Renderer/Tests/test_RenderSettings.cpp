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
	EXPECT_FALSE(a.tessellationSupported);
	EXPECT_TRUE(a.enableTessellation);
	EXPECT_FLOAT_EQ(a.tessMinDistance, 16.0f);
	EXPECT_FLOAT_EQ(a.tessMaxDistance, 320.0f);
	EXPECT_FLOAT_EQ(a.tessMaxFactor, 8.0f);
	EXPECT_FLOAT_EQ(a.waterTessMaxFactor, 4.0f);
}

TEST(RenderSettingsTest, ApplyCloudQualityPresetsSetsExpectedValues)
{
	RenderSettingsData s{};

	RenderSettings::ApplyCloudQualityPreset(s, ECloudQualityPreset::Low);
	EXPECT_EQ(s.cloudQualityPreset, ECloudQualityPreset::Low);
	EXPECT_EQ(s.cloudMaxSteps, 32u);
	EXPECT_FLOAT_EQ(s.cloudTemporalBlend, 0.78f);
	EXPECT_EQ(s.cloudShadowMapResolution, 256u);

	RenderSettings::ApplyCloudQualityPreset(s, ECloudQualityPreset::Medium);
	EXPECT_EQ(s.cloudQualityPreset, ECloudQualityPreset::Medium);
	EXPECT_EQ(s.cloudMaxSteps, 48u);
	EXPECT_FLOAT_EQ(s.cloudTemporalBlend, 0.82f);
	EXPECT_EQ(s.cloudShadowMapResolution, 512u);

	RenderSettings::ApplyCloudQualityPreset(s, ECloudQualityPreset::High);
	EXPECT_EQ(s.cloudQualityPreset, ECloudQualityPreset::High);
	EXPECT_EQ(s.cloudMaxSteps, 64u);
	EXPECT_FLOAT_EQ(s.cloudTemporalBlend, 0.85f);
	EXPECT_EQ(s.cloudShadowMapResolution, 768u);
}

TEST(RenderSettingsTest, NewCloudAndAtmosphereDebugViewsHaveExpectedIndices)
{
	EXPECT_EQ(static_cast<uint32_t>(EDebugViewMode::AerialPerspectiveFroxels), 14u);
	EXPECT_EQ(static_cast<uint32_t>(EDebugViewMode::CloudDensity), 15u);
	EXPECT_EQ(static_cast<uint32_t>(EDebugViewMode::CloudStepCount), 16u);
	EXPECT_EQ(static_cast<uint32_t>(EDebugViewMode::CloudShadowMap), 17u);
	EXPECT_EQ(static_cast<uint32_t>(EDebugViewMode::CloudWeatherMap), 18u);
	EXPECT_EQ(static_cast<uint32_t>(EDebugViewMode::CloudTileCostHeatmap), 19u);
}

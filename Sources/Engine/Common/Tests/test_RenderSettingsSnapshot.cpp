#include <Common/RenderSettings.hpp>
#include <gtest/gtest.h>
#include <thread>

using namespace BetterThanNothing;

TEST(RenderSettingsSnapshotTest, ScopedThreadSnapshotIsolatesThreadMutations)
{
	auto& global = RenderSettings::Get();
	const int prevMaxLights = global.maxPointLights;
	global.maxPointLights = 123;

	int threadObservedBefore = 0;
	int threadObservedAfter = 0;

	std::jthread worker([&]() {
		RenderSettingsData snapshot = global;
		snapshot.maxPointLights = 777;
		{
			RenderSettings::ScopedThreadSnapshot bind(snapshot);
			threadObservedBefore = RenderSettings::Get().maxPointLights;
			RenderSettings::Get().maxPointLights = 999;
			threadObservedAfter = RenderSettings::Get().maxPointLights;
		}
		EXPECT_EQ(RenderSettings::Get().maxPointLights, 123);
	});
	worker.join();

	EXPECT_EQ(threadObservedBefore, 777);
	EXPECT_EQ(threadObservedAfter, 999);
	EXPECT_EQ(global.maxPointLights, 123);

	global.maxPointLights = prevMaxLights;
}

TEST(WeatherPresetControllerTest, ConvergesAndSnapsToTargetPreset)
{
	RenderSettingsData		settings{};
	WeatherPresetController controller;

	settings.weatherPreset = EWeatherPreset::Fog;
	settings.weatherTransitionSpeed = 10.0f;

	for (int i = 0; i < 200; ++i)
		controller.Apply(settings, 0.05f);

	EXPECT_FLOAT_EQ(settings.cloudCoverage, 0.0f);
	EXPECT_FLOAT_EQ(settings.atmosphereDensityScale, 3.0f);
	EXPECT_FLOAT_EQ(settings.cloudShadowStrength, 0.0f);
}

#include <Scene/SceneObject_Components.hpp>
#include <gtest/gtest.h>

#include <cmath>

using namespace BetterThanNothing;

TEST(CameraComponentTest, DefaultSunny16GivesExpectedEV100AndExposure)
{
	const CameraComponent cam;

	EXPECT_FLOAT_EQ(cam.aperture, 11.0f);
	EXPECT_FLOAT_EQ(cam.shutterSpeed, 1.0f / 125.0f);
	EXPECT_FLOAT_EQ(cam.iso, 100.0f);
	EXPECT_FLOAT_EQ(cam.evCompensation, 0.0f);

	const float ev100 = cam.GetEV100();
	EXPECT_NEAR(ev100, 13.8846f, 0.01f);

	const float expectedExposure = 1.0f / (1.2f * std::exp2(ev100));
	EXPECT_NEAR(cam.GetExposure(), expectedExposure, 1e-8f);
}

TEST(CameraComponentTest, SetPhysicalExposureUpdatesEV100)
{
	CameraComponent cam;
	cam.SetPhysicalExposure(2.8f, 1.0f / 60.0f, 200.0f, 1.0f);

	// EV100 = log2((2.8^2 / (1/60)) * (100 / 200)) - 1.0 = log2(235.2) - 1.0 ~= 6.8777
	EXPECT_NEAR(cam.GetEV100(), std::log2(235.2f) - 1.0f, 1e-3f);
}

TEST(CameraComponentTest, SetExposureSolvesForEvCompensation)
{
	CameraComponent cam;
	cam.SetExposure(1.0f);

	// GetExposure must round-trip to the requested value.
	EXPECT_NEAR(cam.GetExposure(), 1.0f, 1e-6f);
}

TEST(CameraComponentTest, PhysicalExposureInputsAreClamped)
{
	CameraComponent cam;
	cam.SetPhysicalExposure(0.1f, 0.0f, 1.0f, 0.0f);

	EXPECT_FLOAT_EQ(cam.aperture, 0.7f);
	EXPECT_FLOAT_EQ(cam.shutterSpeed, 1e-6f);
	EXPECT_FLOAT_EQ(cam.iso, 10.0f);
}

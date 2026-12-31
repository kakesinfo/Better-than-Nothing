#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/WindSystem.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <thread>

using namespace BetterThanNothing;

TEST(WindSystemTest, BeaufortScaleConversionsAndMetadata)
{
	EXPECT_EQ(SpeedToBeaufort(0.0f), 0);
	EXPECT_EQ(SpeedToBeaufort(-1.0f), 0);
	EXPECT_EQ(SpeedToBeaufort(2.0f), 2);
	EXPECT_EQ(SpeedToBeaufort(9.0f), 5);
	EXPECT_EQ(SpeedToBeaufort(34.0f), 12);
	EXPECT_EQ(SpeedToBeaufort(100.0f), 12);

	EXPECT_FLOAT_EQ(BeaufortToSpeed(-2), 0.0f);
	EXPECT_FLOAT_EQ(BeaufortToSpeed(0), 0.0f);
	EXPECT_FLOAT_EQ(BeaufortToSpeed(5), kBeaufortScale[5].representativeSpeedMs);
	EXPECT_FLOAT_EQ(BeaufortToSpeed(99), kBeaufortScale[12].representativeSpeedMs);

	EXPECT_STREQ(GetBeaufortName(0), "Calm");
	EXPECT_STREQ(GetBeaufortName(2), "Light breeze");
	EXPECT_STREQ(GetBeaufortEffect(2), "Leaves rustle");
	EXPECT_NE(GetBeaufortName(12), nullptr);
}

TEST(WindSystemTest, PauseResumeIsDeterministicWithNoJump)
{
	WindComponent wind{};
	wind.baseSpeed = 6.0f;
	wind.gustStrength = 0.8f;
	wind.gustFrequency = 0.5f;
	wind.turbulenceAmplitude = 0.4f;

	WindSystem::EvaluateComponent(wind, 0.25f);
	WindSystem::EvaluateComponent(wind, 0.25f);
	const float	  tBeforePause = wind.windTime;
	const float	  speedBeforePause = wind.effectiveSpeed;
	const Vector3 dirBeforePause = wind.effectiveDirection;
	const float	  gustBeforePause = wind.currentGustFactor;

	wind.paused = true;
	WindSystem::EvaluateComponent(wind, 5.0f);
	WindSystem::EvaluateComponent(wind, 10.0f);

	EXPECT_FLOAT_EQ(wind.windTime, tBeforePause);
	EXPECT_FLOAT_EQ(wind.effectiveSpeed, speedBeforePause);
	EXPECT_FLOAT_EQ(wind.effectiveDirection.GetX(), dirBeforePause.GetX());
	EXPECT_FLOAT_EQ(wind.effectiveDirection.GetY(), dirBeforePause.GetY());
	EXPECT_FLOAT_EQ(wind.effectiveDirection.GetZ(), dirBeforePause.GetZ());
	EXPECT_FLOAT_EQ(wind.currentGustFactor, gustBeforePause);

	wind.paused = false;
	WindSystem::EvaluateComponent(wind, 0.25f);
	EXPECT_NEAR(wind.windTime, tBeforePause + 0.25f, 1e-5f);

	// Independent component stepped directly to same windTime must match identically.
	WindComponent reference{};
	reference.baseSpeed = 6.0f;
	reference.gustStrength = 0.8f;
	reference.gustFrequency = 0.5f;
	reference.turbulenceAmplitude = 0.4f;
	reference.windTime = wind.windTime;
	WindSystem::EvaluateComponent(reference, 0.0f);

	EXPECT_NEAR(wind.effectiveSpeed, reference.effectiveSpeed, 1e-5f);
	EXPECT_NEAR(wind.currentGustFactor, reference.currentGustFactor, 1e-5f);
	EXPECT_NEAR(wind.effectiveDirection.GetX(), reference.effectiveDirection.GetX(), 1e-5f);
	EXPECT_NEAR(wind.effectiveDirection.GetZ(), reference.effectiveDirection.GetZ(), 1e-5f);
}

TEST(WindSystemTest, GlobalOverrideReplacesSimulation)
{
	WindComponent wind{};
	wind.overrideEnabled = true;
	wind.overrideVector = Vector3(0.0f, 3.0f, 4.0f);
	wind.gustStrength = 2.0f;
	wind.turbulenceAmplitude = 2.0f;

	WindSystem::EvaluateComponent(wind, 1.0f);
	EXPECT_NEAR(wind.effectiveSpeed, 5.0f, 1e-5f);
	EXPECT_NEAR(wind.effectiveDirection.GetX(), 0.0f, 1e-5f);
	EXPECT_NEAR(wind.effectiveDirection.GetY(), 0.6f, 1e-5f);
	EXPECT_NEAR(wind.effectiveDirection.GetZ(), 0.8f, 1e-5f);
	EXPECT_FLOAT_EQ(wind.currentGustFactor, 0.0f);
	EXPECT_FLOAT_EQ(wind.cpuTurbulenceSample.Magnitude(), 0.0f);

	const WindStateSnapshot snap = WindSystem::ExtractSnapshot(wind);
	const Vector3			sampled = WindSystem::SampleWind(snap, Vector3(42.0f, 5.0f, -17.0f), Vector3(0.0f, 1.0f, 0.0f));
	EXPECT_NEAR(sampled.GetX(), 0.0f, 1e-5f);
	EXPECT_NEAR(sampled.GetY(), 2.0f, 1e-5f);
	EXPECT_NEAR(sampled.GetZ(), 4.0f, 1e-5f);
}

TEST(WindSystemTest, SampleWindAppliesCounterWindAndCurlTurbulence)
{
	WindComponent wind{};
	wind.baseSpeed = 8.0f;
	wind.gustStrength = 0.0f;
	wind.turbulenceAmplitude = 0.5f;
	wind.turbulenceScale = 0.1f;
	WindSystem::EvaluateComponent(wind, 1.0f);

	const WindStateSnapshot snap = WindSystem::ExtractSnapshot(wind);
	const Vector3			objVel(2.0f, 0.0f, -1.0f);
	const Vector3			a = WindSystem::SampleWind(snap, Vector3(1.0f, 0.0f, 2.0f), Vector3::Zero);
	const Vector3			aWithVel = WindSystem::SampleWind(snap, Vector3(1.0f, 0.0f, 2.0f), objVel);
	EXPECT_NEAR(aWithVel.GetX(), a.GetX() - objVel.GetX(), 1e-5f);
	EXPECT_NEAR(aWithVel.GetY(), a.GetY() - objVel.GetY(), 1e-5f);
	EXPECT_NEAR(aWithVel.GetZ(), a.GetZ() - objVel.GetZ(), 1e-5f);

	const Vector3 b = WindSystem::SampleWind(snap, Vector3(17.3f, 0.0f, -9.8f), Vector3::Zero);
	EXPECT_GT(Vector3::Distance2(a, b), 1e-4f);
}

TEST(WindSystemTest, UpdateWindPublishesDoubleBufferedSnapshot)
{
	entt::registry	   registry;
	const entt::entity e = registry.create();
	auto&			   wind = registry.emplace<WindComponent>(e);
	wind.baseSpeed = 11.2f;
	wind.azimuthDegrees = 90.0f;
	wind.directionDriftAmplitudeDeg = 0.0f;
	wind.gustStrength = 0.0f;

	WindSystem::UpdateWind(registry, 0.5f);
	const WindStateSnapshot published = WindSystem::GetPublishedState();
	EXPECT_TRUE(published.valid);
	EXPECT_NEAR(published.speed, 11.2f, 1e-4f);
	EXPECT_NEAR(published.windTime, 0.5f, 1e-5f);
	EXPECT_NEAR(published.direction.GetX(), 0.0f, 1e-4f);
	EXPECT_NEAR(published.direction.GetZ(), 1.0f, 1e-4f);
}

TEST(WindSystemTest, HybridAltitudeWindUsesOffsetAndSpeedRatioWithoutGusts)
{
	WindComponent wind{};
	wind.azimuthDegrees = 30.0f;
	wind.baseSpeed = 5.0f;
	wind.gustStrength = 1.5f;
	wind.gustFrequency = 0.8f;
	wind.directionDriftAmplitudeDeg = 20.0f;
	wind.altitudeIndependent = false;
	wind.altitudeAzimuthOffsetDeg = 60.0f; // 30 + 60 = 90 deg -> (0, 0, 1)
	wind.altitudeSpeedScale = 4.0f;		   // 5 * 4 = 20 m/s

	WindSystem::EvaluateComponent(wind, 0.3f);
	const float speedT1 = wind.effectiveAltitudeSpeed;
	const float dirXT1 = wind.effectiveAltitudeDirection.GetX();
	const float dirZT1 = wind.effectiveAltitudeDirection.GetZ();

	WindSystem::EvaluateComponent(wind, 0.7f);
	EXPECT_NEAR(wind.effectiveAltitudeSpeed, 20.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeSpeed, speedT1, 1e-5f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetX(), 0.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetZ(), 1.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetX(), dirXT1, 1e-5f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetZ(), dirZT1, 1e-5f);

	const WindStateSnapshot snap = WindSystem::ExtractSnapshot(wind);
	const Vector3			altVec = WindSystem::SampleAltitudeWind(snap, Vector3(1.0f, 2.0f, 3.0f));
	EXPECT_NEAR(altVec.GetX(), -1.0f, 1e-4f);
	EXPECT_NEAR(altVec.GetY(), -2.0f, 1e-4f);
	EXPECT_NEAR(altVec.GetZ(), 17.0f, 1e-4f);
}

TEST(WindSystemTest, IndependentAltitudeWindIgnoresSurfaceWind)
{
	WindComponent wind{};
	wind.azimuthDegrees = 0.0f;
	wind.baseSpeed = 2.0f;
	wind.altitudeIndependent = true;
	wind.altitudeAzimuthDegrees = 180.0f; // (-1, 0, 0)
	wind.altitudeSpeed = 35.0f;

	WindSystem::EvaluateComponent(wind, 0.5f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetX(), -1.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetZ(), 0.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeSpeed, 35.0f, 1e-4f);

	// Changing surface wind must not affect independent altitude wind.
	wind.azimuthDegrees = 123.0f;
	wind.baseSpeed = 18.0f;
	WindSystem::EvaluateComponent(wind, 0.5f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetX(), -1.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetZ(), 0.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeSpeed, 35.0f, 1e-4f);
}

TEST(WindSystemTest, GlobalOverrideOverridesAltitudeWindAndSnapshotInterpolates)
{
	WindComponent wind{};
	wind.altitudeIndependent = true;
	wind.altitudeAzimuthDegrees = 0.0f;
	wind.altitudeSpeed = 10.0f;
	WindSystem::EvaluateComponent(wind, 0.1f);

	// Change speed and evaluate so prevAltitude != altitude.
	wind.altitudeAzimuthDegrees = 90.0f;
	wind.altitudeSpeed = 30.0f;
	WindSystem::EvaluateComponent(wind, 0.1f);

	const WindStateSnapshot snap = WindSystem::ExtractSnapshot(wind);
	EXPECT_NEAR(snap.GetInterpolatedAltitudeSpeed(0.0f), 10.0f, 1e-4f);
	EXPECT_NEAR(snap.GetInterpolatedAltitudeSpeed(0.5f), 20.0f, 1e-4f);
	EXPECT_NEAR(snap.GetInterpolatedAltitudeSpeed(1.0f), 30.0f, 1e-4f);
	const Vector3 midDir = snap.GetInterpolatedAltitudeDirection(0.5f);
	EXPECT_NEAR(midDir.GetX(), 0.7071f, 1e-3f);
	EXPECT_NEAR(midDir.GetZ(), 0.7071f, 1e-3f);

	wind.overrideEnabled = true;
	wind.overrideVector = Vector3(0.0f, 3.0f, 4.0f);
	WindSystem::EvaluateComponent(wind, 0.1f);
	EXPECT_NEAR(wind.effectiveAltitudeSpeed, 5.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetX(), 0.0f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetY(), 0.6f, 1e-4f);
	EXPECT_NEAR(wind.effectiveAltitudeDirection.GetZ(), 0.8f, 1e-4f);
}

TEST(WindSystemTest, OverrideZeroVectorIsSafe)
{
	WindComponent wind{};
	wind.overrideEnabled = true;
	wind.overrideVector = Vector3::Zero;
	WindSystem::EvaluateComponent(wind, 0.1f);
	EXPECT_FLOAT_EQ(wind.effectiveSpeed, 0.0f);
	EXPECT_FLOAT_EQ(wind.effectiveAltitudeSpeed, 0.0f);
	EXPECT_TRUE(std::isfinite(wind.effectiveDirection.GetX()));
	EXPECT_TRUE(std::isfinite(wind.effectiveDirection.GetY()));
	EXPECT_TRUE(std::isfinite(wind.effectiveDirection.GetZ()));
	EXPECT_NEAR(wind.effectiveDirection.Magnitude(), 1.0f, 1e-4f);
}

TEST(WindSystemTest, BeaufortZeroAndElevationAndGustClamp)
{
	WindComponent wind{};
	wind.baseSpeed = 0.0f;
	wind.turbulenceAmplitude = 1.5f;
	wind.elevationDegrees = 90.0f; // must clamp to 45 deg
	wind.gustStrength = 10.0f;	   // must clamp to [0, 2]
	WindSystem::EvaluateComponent(wind, 0.5f);

	EXPECT_FLOAT_EQ(wind.effectiveSpeed, 0.0f);
	EXPECT_NEAR(wind.effectiveDirection.GetY(), std::sin(45.0f * 3.14159265359f / 180.0f), 1e-4f);

	const WindStateSnapshot snap = WindSystem::ExtractSnapshot(wind);
	EXPECT_LE(snap.gustStrength, 2.0f);
	const Vector3 sampled = WindSystem::SampleWind(snap, Vector3(3.0f, 0.0f, 4.0f), Vector3::Zero);
	EXPECT_FLOAT_EQ(sampled.Magnitude(), 0.0f);

	// Even with extreme gustStrength, evaluated speed must remain non-negative.
	wind.baseSpeed = 10.0f;
	WindSystem::EvaluateComponent(wind, 0.25f);
	EXPECT_GE(wind.effectiveSpeed, 0.0f);
	EXPECT_GE(Vector3::Dot(WindSystem::SampleWind(WindSystem::ExtractSnapshot(wind), Vector3(1.0f, 0.0f, 2.0f), Vector3::Zero), wind.effectiveDirection), -1e-4f);
}

TEST(WindSystemTest, CloudWindOffsetAccumulatesWithoutTeleport)
{
	WindComponent wind{};
	wind.altitudeIndependent = true;
	wind.altitudeAzimuthDegrees = 0.0f; // (+1, 0, 0)
	wind.altitudeSpeed = 20.0f;
	wind.cloudMultiplier = 1.0f;
	for (int i = 0; i < 100; ++i)
		WindSystem::EvaluateComponent(wind, 1.0f);
	const Vector3 offsetBefore = wind.cloudWindOffset;
	EXPECT_NEAR(offsetBefore.GetX(), 2000.0f, 1e-2f);

	// Abruptly change altitude speed and direction: next frame must move only by newDir * newSpeed * dt.
	wind.altitudeAzimuthDegrees = 90.0f; // (0, 0, +1)
	wind.altitudeSpeed = 50.0f;
	WindSystem::EvaluateComponent(wind, 0.016f);
	const Vector3 delta = wind.cloudWindOffset - offsetBefore;
	EXPECT_NEAR(delta.GetX(), 0.0f, 1e-3f);
	EXPECT_NEAR(delta.GetZ(), 50.0f * 0.016f, 1e-3f);
}

TEST(WindSystemTest, PublishAndGetPublishedStateThreadSafe)
{
	std::atomic<bool> done{false};
	std::atomic<int>  tornCount{0};

	std::thread writer([&]() {
		for (int i = 1; i <= 5000; ++i)
		{
			WindStateSnapshot s{};
			s.valid = true;
			s.speed = static_cast<float>(i);
			s.prevSpeed = static_cast<float>(i);
			s.windTime = static_cast<float>(i);
			s.prevWindTime = static_cast<float>(i);
			WindSystem::PublishState(s);
		}
		done.store(true, std::memory_order_release);
	});

	auto readerFn = [&]() {
		while (!done.load(std::memory_order_acquire))
		{
			const WindStateSnapshot s = WindSystem::GetPublishedState();
			if (s.valid && (s.speed != s.prevSpeed || s.speed != s.windTime || s.windTime != s.prevWindTime))
				tornCount.fetch_add(1, std::memory_order_relaxed);
		}
	};

	std::thread r1(readerFn);
	std::thread r2(readerFn);
	writer.join();
	r1.join();
	r2.join();

	EXPECT_EQ(tornCount.load(), 0);
}

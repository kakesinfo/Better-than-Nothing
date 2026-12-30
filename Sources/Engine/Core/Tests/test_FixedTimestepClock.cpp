#include <Common/EKey.hpp>
#include <Common/RenderSettings.hpp>
#include <Core/FixedTimestepClock.hpp>
#include <Core/System/CameraControllerSystem.hpp>
#include <Math/Vector2.hpp>
#include <Platform/LegacyInputManager.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <Scene/System/CameraSystem.hpp>
#include <Scene/System/SystemManager.hpp>
#include <Scene/System/TransformSystem.hpp>
#include <Scene/System/UpdateSystem.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <limits>

using namespace BetterThanNothing;

TEST(FixedTimestepClockTest, ConsumesExactFixedSteps)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 1.0f / 60.0f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	const auto res = clock.Advance(1.0f / 60.0f, config);
	EXPECT_EQ(res.steps, 1u);
	EXPECT_FLOAT_EQ(res.fixedDeltaTime, 1.0f / 60.0f);
	EXPECT_NEAR(res.alpha, 0.0f, 1e-5f);
	EXPECT_FALSE(res.capped);
	EXPECT_FALSE(res.droppedAccumulator);
	EXPECT_EQ(clock.GetTotalSteps(), 1u);
}

TEST(FixedTimestepClockTest, AccumulatesFractionalRemaindersAndComputesAlpha)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	const auto r1 = clock.Advance(0.01f, config);
	EXPECT_EQ(r1.steps, 0u);
	EXPECT_NEAR(r1.alpha, 0.5f, 1e-5f);

	const auto r2 = clock.Advance(0.015f, config);
	EXPECT_EQ(r2.steps, 1u);
	EXPECT_NEAR(r2.alpha, 0.25f, 1e-5f);
	EXPECT_EQ(clock.GetTotalSteps(), 1u);
	EXPECT_NEAR(clock.GetSimulationTime(), 0.02, 1e-6);
}

TEST(FixedTimestepClockTest, ClampsLongHitchAndCapsSubstepsDroppingExcess)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 1.0f / 60.0f, .maxFrameTime = 0.25f, .maxSubsteps = 4u, .enableInterpolation = true};

	const auto res = clock.Advance(10.0f, config);
	EXPECT_FLOAT_EQ(res.clampedFrameTime, 0.25f);
	EXPECT_EQ(res.steps, 4u);
	EXPECT_TRUE(res.capped);
	EXPECT_TRUE(res.droppedAccumulator);
	EXPECT_DOUBLE_EQ(clock.GetAccumulator(), 0.0);
	EXPECT_FLOAT_EQ(res.alpha, 1.0f);
}

TEST(FixedTimestepClockTest, DisablingInterpolationForcesAlphaOne)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = false};

	const auto res = clock.Advance(0.01f, config);
	EXPECT_EQ(res.steps, 0u);
	EXPECT_FLOAT_EQ(res.alpha, 1.0f);
}

TEST(FixedTimestepClockTest, ResetClearsAccumulator)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	(void)clock.Advance(0.015f, config);
	EXPECT_GT(clock.GetAccumulator(), 0.0);
	clock.Reset();
	EXPECT_DOUBLE_EQ(clock.GetAccumulator(), 0.0);
}

TEST(FixedTimestepClockTest, RejectsNonFiniteAndNegativeInputs)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	const float badInputs[] = {
		0.0f,
		-0.5f,
		std::numeric_limits<float>::quiet_NaN(),
		std::numeric_limits<float>::infinity(),
		-std::numeric_limits<float>::infinity(),
	};

	for (const float dt : badInputs)
	{
		const auto res = clock.Advance(dt, config);
		EXPECT_EQ(res.steps, 0u);
		EXPECT_FLOAT_EQ(res.clampedFrameTime, 0.0f);
		EXPECT_DOUBLE_EQ(clock.GetAccumulator(), 0.0);
	}
}

TEST(FixedTimestepClockTest, SanitizesInvalidConfig)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig badConfig{
		.fixedDeltaTime = std::numeric_limits<float>::quiet_NaN(),
		.maxFrameTime = -1.0f,
		.maxSubsteps = 0u,
		.enableInterpolation = true,
	};

	const auto res = clock.Advance(1.0f / 60.0f, badConfig);
	EXPECT_FLOAT_EQ(res.fixedDeltaTime, FixedTimestepClock::kDefaultFixedDeltaTime);
	EXPECT_EQ(res.steps, 1u);
}

TEST(FixedTimestepClockTest, RobotRotationAndCameraMovementMatchAcrossFrameRates)
{
	auto simulateOneSecond = [](const int renderFps) {
		Scene		  scene(nullptr);
		SystemManager systems;
		systems.AddSystem<CameraControllerSystem>();
		systems.AddSystem<UpdateSystem>();
		systems.AddSystem<TransformSystem>();
		systems.AddSystem<CameraSystem>();

		SceneObject camera = scene.InitCamera(55.0f, 0.1f, 1000.0f);
		camera.GetTransform().SetPosition(Vector3(0.0f, 2.0f, 10.0f));
		auto& controller = camera.AddComponent<CameraControllerComponent>();
		controller.moveSpeed = 12.0f;
		controller.SetYawPitch(camera.GetTransform(), 0.0f, 0.0f);

		SceneObject robot = scene.CreateObject("Robot");
		robot.AddComponent<UpdateComponent>().onUpdate = [](SceneObject& obj, const float dt) {
			obj.GetTransform().Rotate(20.0f * dt, Vector3::Up);
		};

		TransformSystem::UpdateTransforms(scene.GetRegistry());
		CameraSystem::UpdateCameras(scene.GetRegistry());

		FixedTimestepClock	clock;
		FixedTimestepConfig config{.fixedDeltaTime = 1.0f / 60.0f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};
		RenderSettingsData	settings{};
		InputSnapshot		heldW{};
		heldW.keys[static_cast<size_t>(EKey::W)] = EKeyAction::Pressed;

		const float frameDt = 1.0f / static_cast<float>(renderFps);
		for (int frame = 0; frame < renderFps; ++frame)
		{
			const auto step = clock.Advance(frameDt, config);
			for (uint32_t s = 0u; s < step.steps; ++s)
			{
				LegacyInputManager::ScopedThreadSnapshot bindInput(heldW);
				RenderSettings::ScopedThreadSnapshot	 bindSettings(settings);
				systems.Update(scene, step.fixedDeltaTime);
			}
		}

		// Flush any final epsilon remainder so all three rates execute the exact same 60 steps.
		while (clock.GetTotalSteps() < 60u)
		{
			LegacyInputManager::ScopedThreadSnapshot bindInput(heldW);
			RenderSettings::ScopedThreadSnapshot	 bindSettings(settings);
			const auto								 step = clock.Advance(config.fixedDeltaTime, config);
			for (uint32_t s = 0u; s < step.steps; ++s)
				systems.Update(scene, step.fixedDeltaTime);
		}

		return std::pair<Quaternion, Vector3>{robot.GetTransform().rotation, camera.GetComponent<CameraComponent>().worldPosition};
	};

	const auto [rot30, pos30] = simulateOneSecond(30);
	const auto [rot60, pos60] = simulateOneSecond(60);
	const auto [rot120, pos120] = simulateOneSecond(120);

	EXPECT_NEAR(rot30.GetW(), rot60.GetW(), 1e-5f);
	EXPECT_NEAR(rot30.GetY(), rot60.GetY(), 1e-5f);
	EXPECT_NEAR(rot120.GetW(), rot60.GetW(), 1e-5f);
	EXPECT_NEAR(rot120.GetY(), rot60.GetY(), 1e-5f);

	EXPECT_NEAR(pos30.GetX(), pos60.GetX(), 1e-4f);
	EXPECT_NEAR(pos30.GetY(), pos60.GetY(), 1e-4f);
	EXPECT_NEAR(pos30.GetZ(), pos60.GetZ(), 1e-4f);
	EXPECT_NEAR(pos120.GetX(), pos60.GetX(), 1e-4f);
	EXPECT_NEAR(pos120.GetY(), pos60.GetY(), 1e-4f);
	EXPECT_NEAR(pos120.GetZ(), pos60.GetZ(), 1e-4f);
}

TEST(FixedTimestepClockTest, ExactMaxSubstepsWithoutExcessDoesNotDrop)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 4u, .enableInterpolation = true};

	const auto res = clock.Advance(0.08f, config);
	EXPECT_EQ(res.steps, 4u);
	EXPECT_FALSE(res.capped);
	EXPECT_FALSE(res.droppedAccumulator);
	EXPECT_NEAR(res.alpha, 0.0f, 1e-5f);
}

TEST(FixedTimestepClockTest, ResetPreservesMonotonicCounters)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	(void)clock.Advance(0.05f, config);
	EXPECT_EQ(clock.GetTotalSteps(), 2u);
	EXPECT_NEAR(clock.GetSimulationTime(), 0.04, 1e-6);
	EXPECT_GT(clock.GetAccumulator(), 0.0);

	clock.Reset();
	EXPECT_DOUBLE_EQ(clock.GetAccumulator(), 0.0);
	EXPECT_EQ(clock.GetTotalSteps(), 2u);
	EXPECT_NEAR(clock.GetSimulationTime(), 0.04, 1e-6);
}

TEST(FixedTimestepClockTest, LongRunDoubleAccumulatorRemainsAccurate)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 1.0f / 60.0f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	// 100,000 frames at half of fixedDeltaTime (1/120 s) -> 50,000 simulation steps.
	for (int i = 0; i < 100000; ++i)
		(void)clock.Advance(1.0f / 120.0f, config);

	EXPECT_NEAR(static_cast<double>(clock.GetTotalSteps()), 50000.0, 2.0);
}

TEST(FixedTimestepClockTest, FixedDeltaTimeLargerThanMaxFrameTimeIsBounded)
{
	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.1f, .maxFrameTime = 0.05f, .maxSubsteps = 8u, .enableInterpolation = true};

	const auto r1 = clock.Advance(0.5f, config);
	EXPECT_EQ(r1.steps, 0u);
	EXPECT_FLOAT_EQ(r1.clampedFrameTime, 0.05f);
	EXPECT_NEAR(r1.alpha, 0.5f, 1e-5f);

	const auto r2 = clock.Advance(0.5f, config);
	EXPECT_EQ(r2.steps, 1u);
	EXPECT_NEAR(r2.alpha, 0.0f, 1e-5f);
}

TEST(FixedTimestepClockTest, InputSnapshotPreservesEdgesAcrossZeroStepAndAppliesOnceOnMultiStep)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::PressKey(static_cast<int>(EKey::W));
	LegacyInputManager::PressKey(static_cast<int>(EKey::H));
	LegacyInputManager::UpdateMousePosition(10.0f, 20.0f);
	LegacyInputManager::UpdateMousePosition(15.0f, 26.0f);

	FixedTimestepClock	clock;
	FixedTimestepConfig config{.fixedDeltaTime = 0.02f, .maxFrameTime = 0.25f, .maxSubsteps = 8u, .enableInterpolation = true};

	// 0-step frame: do NOT call CaptureAndResetFrame() -> edges and deltas stay pending.
	const auto zeroStep = clock.Advance(0.01f, config);
	ASSERT_EQ(zeroStep.steps, 0u);
	EXPECT_TRUE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
	EXPECT_FLOAT_EQ(LegacyInputManager::GetMouseDelta().GetX(), 5.0f);

	// 2-step frame: capture once, apply edges/deltas only on substep 0, keep held W for substep 1.
	const auto multiStep = clock.Advance(0.03f, config);
	ASSERT_EQ(multiStep.steps, 2u);
	InputSnapshot snap = LegacyInputManager::CaptureAndResetFrame();
	for (uint32_t s = 0u; s < multiStep.steps; ++s)
	{
		LegacyInputManager::ScopedThreadSnapshot bind(snap);
		EXPECT_TRUE(LegacyInputManager::IsKeyPressed(EKey::W));
		if (s == 0u)
		{
			EXPECT_TRUE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
			EXPECT_FLOAT_EQ(LegacyInputManager::GetMouseDelta().GetX(), 5.0f);
			EXPECT_FLOAT_EQ(LegacyInputManager::GetMouseDelta().GetY(), 6.0f);
		}
		else
		{
			EXPECT_FALSE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
			EXPECT_FLOAT_EQ(LegacyInputManager::GetMouseDelta().GetX(), 0.0f);
			EXPECT_FLOAT_EQ(LegacyInputManager::GetMouseDelta().GetY(), 0.0f);
		}
		if (s == 0u)
			snap.ClearEdgesAndDeltas();
	}
}
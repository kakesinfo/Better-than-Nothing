#include <Platform/LegacyInputManager.hpp>
#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <Math/Vector2.hpp>
#include <gtest/gtest.h>
#include <thread>

using namespace BetterThanNothing;

namespace
{
	constexpr int kH = static_cast<int>(EKey::H);
	constexpr int kLeft = static_cast<int>(EMouseButton::Left);
	constexpr int kRight = static_cast<int>(EMouseButton::Right);
}

TEST(LegacyInputManagerTest, KeyEdgeSurvivesSameBatchReleaseAndClearsAtEndFrame)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::UpdateKey(kH, EKeyAction::Pressed);
	LegacyInputManager::UpdateKey(kH, EKeyAction::Released);
	EXPECT_TRUE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
	EXPECT_FALSE(LegacyInputManager::IsKeyPressed(EKey::H));
	LegacyInputManager::EndFrame();
	EXPECT_FALSE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
}

TEST(LegacyInputManagerTest, HeldKeyDoesNotRetriggerButNewPressDoes)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::PressKey(kH);
	EXPECT_TRUE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
	LegacyInputManager::EndFrame();
	LegacyInputManager::PressKey(kH); // repeated down while already held
	EXPECT_FALSE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
	LegacyInputManager::ReleaseKey(kH);
	LegacyInputManager::PressKey(kH);
	EXPECT_TRUE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
}

TEST(LegacyInputManagerTest, MouseEdgeAndPressPositionSurviveMotionAndSameBatchRelease)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::UpdateMouseButton(kRight, EMouseButtonAction::Pressed, 10.0f, 20.0f);
	LegacyInputManager::UpdateMousePosition(30.0f, 40.0f);
	LegacyInputManager::UpdateMouseButton(kRight, EMouseButtonAction::Released, 30.0f, 40.0f);

	EXPECT_TRUE(LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right));
	EXPECT_FALSE(LegacyInputManager::IsMouseButtonPressed(EMouseButton::Right));
	const Vector2 press = LegacyInputManager::GetMouseButtonPressPosition(EMouseButton::Right);
	EXPECT_FLOAT_EQ(press.GetX(), 10.0f);
	EXPECT_FLOAT_EQ(press.GetY(), 20.0f);
	const Vector2 current = LegacyInputManager::GetMousePosition();
	EXPECT_FLOAT_EQ(current.GetX(), 30.0f);
	EXPECT_FLOAT_EQ(current.GetY(), 40.0f);

	LegacyInputManager::EndFrame();
	EXPECT_FALSE(LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right));
}

TEST(LegacyInputManagerTest, ButtonDownCoordinatesDoNotRequirePriorMotion)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::UpdateMouseButton(kRight, EMouseButtonAction::Pressed, 12.0f, 34.0f);
	const Vector2 current = LegacyInputManager::GetMousePosition();
	const Vector2 press = LegacyInputManager::GetMouseButtonPressPosition(EMouseButton::Right);
	EXPECT_FLOAT_EQ(current.GetX(), 12.0f);
	EXPECT_FLOAT_EQ(current.GetY(), 34.0f);
	EXPECT_FLOAT_EQ(press.GetX(), 12.0f);
	EXPECT_FLOAT_EQ(press.GetY(), 34.0f);
}

TEST(LegacyInputManagerTest, ButtonCoordinatesLatchWithoutInjectingCameraDelta)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::UpdateMousePosition(10.0f, 20.0f);
	LegacyInputManager::EndFrame();
	LegacyInputManager::UpdateMousePosition(15.0f, 25.0f);
	LegacyInputManager::EndFrame();

	LegacyInputManager::UpdateMouseButton(kLeft, EMouseButtonAction::Pressed, 100.0f, 120.0f);
	EXPECT_EQ(LegacyInputManager::GetMouseDelta(), Vector2::Zero);
	const Vector2 current = LegacyInputManager::GetMousePosition();
	const Vector2 press = LegacyInputManager::GetMouseButtonPressPosition(EMouseButton::Left);
	EXPECT_FLOAT_EQ(current.GetX(), 100.0f);
	EXPECT_FLOAT_EQ(current.GetY(), 120.0f);
	EXPECT_FLOAT_EQ(press.GetX(), 100.0f);
	EXPECT_FLOAT_EQ(press.GetY(), 120.0f);

	LegacyInputManager::UpdateMousePosition(110.0f, 130.0f);
	const Vector2 delta = LegacyInputManager::GetMouseDelta();
	EXPECT_FLOAT_EQ(delta.GetX(), 10.0f);
	EXPECT_FLOAT_EQ(delta.GetY(), 10.0f);
}

TEST(LegacyInputManagerTest, HeldMouseButtonDoesNotRetriggerEdge)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::PressMouseButton(kRight);
	EXPECT_TRUE(LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right));
	LegacyInputManager::EndFrame();
	EXPECT_TRUE(LegacyInputManager::IsMouseButtonPressed(EMouseButton::Right));
	EXPECT_FALSE(LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right));
	LegacyInputManager::PressMouseButton(kRight);
	EXPECT_FALSE(LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right));
}

TEST(LegacyInputManagerTest, CaptureAndResetFrameProvidesIsolatedThreadSnapshot)
{
	LegacyInputManager::Initialize();
	LegacyInputManager::UpdateMousePosition(10.0f, 20.0f);
	LegacyInputManager::UpdateMousePosition(25.0f, 40.0f);
	LegacyInputManager::UpdateKey(static_cast<int>(EKey::H), EKeyAction::Pressed);
	LegacyInputManager::UpdateKey(static_cast<int>(EKey::H), EKeyAction::Released);

	const InputSnapshot snapshot = LegacyInputManager::CaptureAndResetFrame();

	// Live state must have reset frame edges and mouse delta.
	EXPECT_FALSE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
	EXPECT_EQ(LegacyInputManager::GetMouseDelta(), Vector2::Zero);

	// Bound snapshot must still expose the captured frame's latched state.
	{
		LegacyInputManager::ScopedThreadSnapshot bind(snapshot);
		EXPECT_TRUE(LegacyInputManager::WasKeyPressedThisFrame(EKey::H));
		EXPECT_FALSE(LegacyInputManager::IsKeyPressed(EKey::H));
		const Vector2 delta = LegacyInputManager::GetMouseDelta();
		EXPECT_FLOAT_EQ(delta.GetX(), 15.0f);
		EXPECT_FLOAT_EQ(delta.GetY(), 20.0f);
	}
}

TEST(LegacyInputManagerTest, ConcurrentProducerAndSnapshotConsumerHaveNoRaces)
{
	LegacyInputManager::Initialize();
	constexpr int kIterations = 2000;

	std::jthread producer([&]() {
		for (int i = 0; i < kIterations; ++i)
		{
			LegacyInputManager::UpdateKey(static_cast<int>(EKey::W), (i & 1) ? EKeyAction::Pressed : EKeyAction::Released);
			LegacyInputManager::UpdateMousePosition(static_cast<float>(i), static_cast<float>(i * 2));
			LegacyInputManager::UpdateMouseButton(kRight, (i & 1) ? EMouseButtonAction::Pressed : EMouseButtonAction::Released, static_cast<float>(i), 10.0f);
			LegacyInputManager::UpdateMouseScroll(1.0f);
		}
	});

	for (int i = 0; i < kIterations; ++i)
	{
		const InputSnapshot						 snapshot = LegacyInputManager::CaptureAndResetFrame();
		LegacyInputManager::ScopedThreadSnapshot bind(snapshot);
		(void)LegacyInputManager::IsKeyPressed(EKey::W);
		(void)LegacyInputManager::WasKeyPressedThisFrame(EKey::W);
		(void)LegacyInputManager::IsMouseButtonPressed(EMouseButton::Right);
		(void)LegacyInputManager::WasMouseButtonPressedThisFrame(EMouseButton::Right);
		(void)LegacyInputManager::GetMouseButtonPressPosition(EMouseButton::Right);
		(void)LegacyInputManager::GetMousePosition();
		(void)LegacyInputManager::GetLastMousePosition();
		(void)LegacyInputManager::GetMouseDelta();
		(void)LegacyInputManager::GetMouseScroll();
	}

	producer.join();
}

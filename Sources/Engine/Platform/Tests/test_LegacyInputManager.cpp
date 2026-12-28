#include <Platform/LegacyInputManager.hpp>
#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <Math/Vector2.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	constexpr int kH = static_cast<int>(EKey::H);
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

/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <array>
#include <cstdint>
#include <mutex>

namespace BetterThanNothing
{
	class Vector2;

	enum class EKey : int16_t;
	enum class EMouseButton : int16_t;

	struct InputSnapshot
	{
		static constexpr int32_t KEYBOARD_KEY_COUNT = 1024;
		static constexpr int32_t MOUSE_BUTTON_COUNT = 32;

		std::array<EKeyAction, KEYBOARD_KEY_COUNT>		   keys{};
		std::array<bool, KEYBOARD_KEY_COUNT>			   keyPressedEdges{};
		std::array<EMouseButtonAction, MOUSE_BUTTON_COUNT> buttons{};
		std::array<bool, MOUSE_BUTTON_COUNT>			   mousePressedEdges{};
		std::array<float, MOUSE_BUTTON_COUNT>			   mouseButtonPressX{};
		std::array<float, MOUSE_BUTTON_COUNT>			   mouseButtonPressY{};

		float mouseX = 0.0f;
		float mouseY = 0.0f;
		float lastMouseX = 0.0f;
		float lastMouseY = 0.0f;
		float mouseDeltaX = 0.0f;
		float mouseDeltaY = 0.0f;
		float mouseScroll = 0.0f;
		bool  hasMousePosition = false;

		void ClearEdgesAndDeltas() noexcept
		{
			keyPressedEdges.fill(false);
			mousePressedEdges.fill(false);
			mouseDeltaX = 0.0f;
			mouseDeltaY = 0.0f;
			mouseScroll = 0.0f;
		}
	};

	struct LegacyInputManager
	{
	protected:
		static constexpr int32_t KEYBOARD_KEY_COUNT = InputSnapshot::KEYBOARD_KEY_COUNT;
		static constexpr int32_t MOUSE_BUTTON_COUNT = InputSnapshot::MOUSE_BUTTON_COUNT;

		static std::mutex s_mutex;

		static EKeyAction m_keys[KEYBOARD_KEY_COUNT];
		static bool		  m_keyPressedEdges[KEYBOARD_KEY_COUNT];

		static float m_mouseX;
		static float m_mouseY;
		static float m_lastMouseX;
		static float m_lastMouseY;
		static float m_mouseDeltaX;
		static float m_mouseDeltaY;
		static float m_mouseScroll;
		static bool	 m_hasMousePosition;

		static EMouseButtonAction m_buttons[MOUSE_BUTTON_COUNT];
		static bool				  m_mousePressedEdges[MOUSE_BUTTON_COUNT];
		static float			  m_mouseButtonPressX[MOUSE_BUTTON_COUNT];
		static float			  m_mouseButtonPressY[MOUSE_BUTTON_COUNT];

	private:
		static void EndFrameUnlocked();
		static void UpdateMouseButtonUnlocked(int button, EMouseButtonAction action);

	public:
		class ScopedThreadSnapshot
		{
		public:
			explicit ScopedThreadSnapshot(const InputSnapshot& snapshot) noexcept;
			~ScopedThreadSnapshot() noexcept;

			ScopedThreadSnapshot(const ScopedThreadSnapshot&) = delete;
			ScopedThreadSnapshot& operator=(const ScopedThreadSnapshot&) = delete;

		private:
			const InputSnapshot* m_previous = nullptr;
		};

		explicit LegacyInputManager() = default;
		~LegacyInputManager() = default;

		static void			 Initialize();
		static void			 EndFrame();
		static InputSnapshot CaptureAndResetFrame();

		static void UpdateKey(int key, EKeyAction action);
		static void PressKey(int key);
		static void ReleaseKey(int key);

		static void UpdateMouseButton(int button, EMouseButtonAction action);
		static void UpdateMouseButton(int button, EMouseButtonAction action, float x, float y);
		static void PressMouseButton(int button);
		static void ReleaseMouseButton(int button);

		static void UpdateMousePosition(float x, float y);
		static void ResetMousePosition();

		static Vector2 GetMousePosition();
		static Vector2 GetLastMousePosition();
		static Vector2 GetMouseDelta();

		static void	 UpdateMouseScroll(float y);
		static float GetMouseScroll();

		static bool	   IsKeyPressed(EKey key);
		static bool	   IsKeyPressed(int16_t key);
		static bool	   IsMouseButtonPressed(EMouseButton button);
		static bool	   IsMouseButtonPressed(int16_t button);
		static bool	   WasKeyPressedThisFrame(EKey key);
		static bool	   WasMouseButtonPressedThisFrame(EMouseButton button);
		static Vector2 GetMouseButtonPressPosition(EMouseButton button);
	};
};

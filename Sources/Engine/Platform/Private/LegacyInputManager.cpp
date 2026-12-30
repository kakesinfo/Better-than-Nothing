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

#include "Platform/LegacyInputManager.hpp"

#include <Common/EKey.hpp>
#include <Common/EMouseButton.hpp>
#include <Math/Vector2.hpp>
#include <algorithm>
#include <cstring>

namespace BetterThanNothing
{
	namespace
	{
		thread_local const InputSnapshot* t_activeSnapshot = nullptr;
	}

	std::mutex LegacyInputManager::s_mutex;

	EKeyAction LegacyInputManager::m_keys[KEYBOARD_KEY_COUNT] = {};
	bool	   LegacyInputManager::m_keyPressedEdges[KEYBOARD_KEY_COUNT] = {};

	float LegacyInputManager::m_mouseX = 0.0f;
	float LegacyInputManager::m_mouseY = 0.0f;
	float LegacyInputManager::m_lastMouseX = 0.0f;
	float LegacyInputManager::m_lastMouseY = 0.0f;
	float LegacyInputManager::m_mouseDeltaX = 0.0f;
	float LegacyInputManager::m_mouseDeltaY = 0.0f;
	float LegacyInputManager::m_mouseScroll = 0.0f;
	bool  LegacyInputManager::m_hasMousePosition = false;

	EMouseButtonAction LegacyInputManager::m_buttons[MOUSE_BUTTON_COUNT] = {};
	bool			   LegacyInputManager::m_mousePressedEdges[MOUSE_BUTTON_COUNT] = {};
	float			   LegacyInputManager::m_mouseButtonPressX[MOUSE_BUTTON_COUNT] = {};
	float			   LegacyInputManager::m_mouseButtonPressY[MOUSE_BUTTON_COUNT] = {};

	LegacyInputManager::ScopedThreadSnapshot::ScopedThreadSnapshot(const InputSnapshot& snapshot) noexcept : m_previous(t_activeSnapshot)
	{
		t_activeSnapshot = &snapshot;
	}

	LegacyInputManager::ScopedThreadSnapshot::~ScopedThreadSnapshot() noexcept
	{
		t_activeSnapshot = m_previous;
	}

	void LegacyInputManager::Initialize()
	{
		std::lock_guard lock(s_mutex);
		std::ranges::fill(m_keys, EKeyAction::Released);
		std::ranges::fill(m_buttons, EMouseButtonAction::Released);
		std::ranges::fill(m_keyPressedEdges, false);
		std::ranges::fill(m_mousePressedEdges, false);
		std::ranges::fill(m_mouseButtonPressX, 0.0f);
		std::ranges::fill(m_mouseButtonPressY, 0.0f);
		m_mouseX = 0.0f;
		m_mouseY = 0.0f;
		m_lastMouseX = 0.0f;
		m_lastMouseY = 0.0f;
		m_mouseDeltaX = 0.0f;
		m_mouseDeltaY = 0.0f;
		m_mouseScroll = 0.0f;
		m_hasMousePosition = false;
	}

	void LegacyInputManager::EndFrameUnlocked()
	{
		std::ranges::fill(m_keyPressedEdges, false);
		std::ranges::fill(m_mousePressedEdges, false);
		m_lastMouseX = m_mouseX;
		m_lastMouseY = m_mouseY;
		m_mouseDeltaX = 0.0f;
		m_mouseDeltaY = 0.0f;
		m_mouseScroll = 0.0f;
	}

	void LegacyInputManager::EndFrame()
	{
		std::lock_guard lock(s_mutex);
		EndFrameUnlocked();
	}

	InputSnapshot LegacyInputManager::CaptureAndResetFrame()
	{
		std::lock_guard lock(s_mutex);
		InputSnapshot	snapshot{};
		std::memcpy(snapshot.keys.data(), m_keys, sizeof(m_keys));
		std::memcpy(snapshot.keyPressedEdges.data(), m_keyPressedEdges, sizeof(m_keyPressedEdges));
		std::memcpy(snapshot.buttons.data(), m_buttons, sizeof(m_buttons));
		std::memcpy(snapshot.mousePressedEdges.data(), m_mousePressedEdges, sizeof(m_mousePressedEdges));
		std::memcpy(snapshot.mouseButtonPressX.data(), m_mouseButtonPressX, sizeof(m_mouseButtonPressX));
		std::memcpy(snapshot.mouseButtonPressY.data(), m_mouseButtonPressY, sizeof(m_mouseButtonPressY));
		snapshot.mouseX = m_mouseX;
		snapshot.mouseY = m_mouseY;
		snapshot.lastMouseX = m_lastMouseX;
		snapshot.lastMouseY = m_lastMouseY;
		snapshot.mouseDeltaX = m_mouseDeltaX;
		snapshot.mouseDeltaY = m_mouseDeltaY;
		snapshot.mouseScroll = m_mouseScroll;
		snapshot.hasMousePosition = m_hasMousePosition;
		EndFrameUnlocked();
		return snapshot;
	}

	void LegacyInputManager::UpdateKey(const int key, const EKeyAction action)
	{
		if (key < 0 || key >= KEYBOARD_KEY_COUNT)
			return;
		std::lock_guard lock(s_mutex);
		if (action == EKeyAction::Pressed && m_keys[key] != EKeyAction::Pressed)
			m_keyPressedEdges[key] = true; // latch through a same-batch release
		m_keys[key] = action;
	}

	void LegacyInputManager::PressKey(const int key)
	{
		UpdateKey(key, EKeyAction::Pressed);
	}

	void LegacyInputManager::ReleaseKey(const int key)
	{
		UpdateKey(key, EKeyAction::Released);
	}

	void LegacyInputManager::UpdateMouseButtonUnlocked(const int button, const EMouseButtonAction action)
	{
		if (button < 0 || button >= MOUSE_BUTTON_COUNT)
			return;
		if (action == EMouseButtonAction::Pressed && m_buttons[button] != EMouseButtonAction::Pressed)
		{
			m_mousePressedEdges[button] = true; // latch through a same-batch release
			m_mouseButtonPressX[button] = m_mouseX;
			m_mouseButtonPressY[button] = m_mouseY;
		}
		m_buttons[button] = action;
	}

	void LegacyInputManager::UpdateMouseButton(const int button, const EMouseButtonAction action)
	{
		std::lock_guard lock(s_mutex);
		UpdateMouseButtonUnlocked(button, action);
	}

	void LegacyInputManager::UpdateMouseButton(const int button, const EMouseButtonAction action, const float x, const float y)
	{
		// Button events carry a position but are not mouse motion. Latch it for
		// picking/press coordinates without injecting a camera rotation delta.
		std::lock_guard lock(s_mutex);
		if (!m_hasMousePosition)
		{
			m_lastMouseX = x;
			m_lastMouseY = y;
			m_hasMousePosition = true;
		}
		m_mouseX = x;
		m_mouseY = y;
		UpdateMouseButtonUnlocked(button, action);
	}

	void LegacyInputManager::PressMouseButton(const int button)
	{
		UpdateMouseButton(button, EMouseButtonAction::Pressed);
	}

	void LegacyInputManager::ReleaseMouseButton(const int button)
	{
		UpdateMouseButton(button, EMouseButtonAction::Released);
	}

	void LegacyInputManager::UpdateMousePosition(const float x, const float y)
	{
		std::lock_guard lock(s_mutex);
		if (m_hasMousePosition)
		{
			m_mouseDeltaX += x - m_mouseX;
			m_mouseDeltaY += y - m_mouseY;
		}
		else
		{
			m_lastMouseX = x;
			m_lastMouseY = y;
			m_hasMousePosition = true;
		}

		m_mouseX = x;
		m_mouseY = y;
	}

	void LegacyInputManager::ResetMousePosition()
	{
		EndFrame();
	}

	Vector2 LegacyInputManager::GetMousePosition()
	{
		if (t_activeSnapshot)
			return {t_activeSnapshot->mouseX, t_activeSnapshot->mouseY};
		std::lock_guard lock(s_mutex);
		return {m_mouseX, m_mouseY};
	}

	Vector2 LegacyInputManager::GetLastMousePosition()
	{
		if (t_activeSnapshot)
			return {t_activeSnapshot->lastMouseX, t_activeSnapshot->lastMouseY};
		std::lock_guard lock(s_mutex);
		return {m_lastMouseX, m_lastMouseY};
	}

	Vector2 LegacyInputManager::GetMouseDelta()
	{
		if (t_activeSnapshot)
			return {t_activeSnapshot->mouseDeltaX, t_activeSnapshot->mouseDeltaY};
		std::lock_guard lock(s_mutex);
		return {m_mouseDeltaX, m_mouseDeltaY};
	}

	void LegacyInputManager::UpdateMouseScroll(const float y)
	{
		std::lock_guard lock(s_mutex);
		m_mouseScroll += y;
	}

	float LegacyInputManager::GetMouseScroll()
	{
		if (t_activeSnapshot)
			return t_activeSnapshot->mouseScroll;
		std::lock_guard lock(s_mutex);
		return m_mouseScroll;
	}

	bool LegacyInputManager::IsKeyPressed(EKey key)
	{
		return IsKeyPressed(static_cast<int16_t>(key));
	}

	bool LegacyInputManager::IsKeyPressed(const int16_t key)
	{
		if (key < 0 || key >= KEYBOARD_KEY_COUNT)
			return false;
		if (t_activeSnapshot)
			return t_activeSnapshot->keys[key] == EKeyAction::Pressed;
		std::lock_guard lock(s_mutex);
		return m_keys[key] == EKeyAction::Pressed;
	}

	bool LegacyInputManager::IsMouseButtonPressed(EMouseButton button)
	{
		return IsMouseButtonPressed(static_cast<int16_t>(button));
	}

	bool LegacyInputManager::IsMouseButtonPressed(const int16_t button)
	{
		if (button < 0 || button >= MOUSE_BUTTON_COUNT)
			return false;
		if (t_activeSnapshot)
			return t_activeSnapshot->buttons[button] == EMouseButtonAction::Pressed;
		std::lock_guard lock(s_mutex);
		return m_buttons[button] == EMouseButtonAction::Pressed;
	}

	bool LegacyInputManager::WasKeyPressedThisFrame(const EKey key)
	{
		const int16_t index = static_cast<int16_t>(key);
		if (index < 0 || index >= KEYBOARD_KEY_COUNT)
			return false;
		if (t_activeSnapshot)
			return t_activeSnapshot->keyPressedEdges[index];
		std::lock_guard lock(s_mutex);
		return m_keyPressedEdges[index];
	}

	bool LegacyInputManager::WasMouseButtonPressedThisFrame(const EMouseButton button)
	{
		const int16_t index = static_cast<int16_t>(button);
		if (index < 0 || index >= MOUSE_BUTTON_COUNT)
			return false;
		if (t_activeSnapshot)
			return t_activeSnapshot->mousePressedEdges[index];
		std::lock_guard lock(s_mutex);
		return m_mousePressedEdges[index];
	}

	Vector2 LegacyInputManager::GetMouseButtonPressPosition(const EMouseButton button)
	{
		const int16_t index = static_cast<int16_t>(button);
		if (index < 0 || index >= MOUSE_BUTTON_COUNT)
			return Vector2::Zero;
		if (t_activeSnapshot)
			return Vector2(t_activeSnapshot->mouseButtonPressX[index], t_activeSnapshot->mouseButtonPressY[index]);
		std::lock_guard lock(s_mutex);
		return Vector2(m_mouseButtonPressX[index], m_mouseButtonPressY[index]);
	}
};

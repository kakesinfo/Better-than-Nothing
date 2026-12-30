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

#include "Platform/Platform.hpp"
#include "Platform/LegacyInputManager.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <format>
#include <functional>
#include <utility>

namespace BetterThanNothing
{
	Platform::Platform(const PlatformCreateInfo& createInfo) : m_createInfo(createInfo)
	{
		m_running.store(true, std::memory_order_relaxed);
		m_windowWidth.store(createInfo.windowWidth, std::memory_order_relaxed);
		m_windowHeight.store(createInfo.windowHeight, std::memory_order_relaxed);
		m_windowLogicalWidth.store(createInfo.windowWidth, std::memory_order_relaxed);
		m_windowLogicalHeight.store(createInfo.windowHeight, std::memory_order_relaxed);
		m_windowResized.store(false, std::memory_order_relaxed);

		if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
			throw std::runtime_error("Cannot init SDL: " + std::string(SDL_GetError()));

		SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN;
		flags |= createInfo.windowFullscreen ? SDL_WINDOW_FULLSCREEN : 0;
		flags |= createInfo.windowResizable ? SDL_WINDOW_RESIZABLE : 0;
		flags |= (createInfo.windowMaximized && !createInfo.windowFullscreen) ? SDL_WINDOW_MAXIMIZED : 0;

		m_window = SDL_CreateWindow(createInfo.windowTitle.c_str(), createInfo.windowWidth, createInfo.windowHeight, flags);

		if (!m_window)
			throw std::runtime_error("Cannot create SDL window: " + std::string(SDL_GetError()));

		RefreshWindowSizes();
	}

	Platform::~Platform()
	{
		if (m_window)
			SDL_DestroyWindow(m_window);
		SDL_Quit();
	}

	std::unique_ptr<Platform> Platform::Create(const PlatformCreateInfo& createInfo)
	{
		return std::make_unique<Platform>(createInfo);
	}

	std::unique_ptr<Platform> Platform::Create(std::string windowTitle, const int32_t windowWidth, const int32_t windowHeight)
	{
		PlatformCreateInfo createInfo;
		createInfo.windowTitle = std::move(windowTitle);
		createInfo.windowWidth = windowWidth;
		createInfo.windowHeight = windowHeight;
		createInfo.windowFullscreen = false;
		createInfo.windowResizable = true;

		return Create(createInfo);
	}

	bool Platform::PollEvents()
	{
		bool	  hadEvents = false;
		SDL_Event event;
		while (SDL_PollEvent(&event))
		{
			hadEvents = true;
			if (m_eventCallback && m_eventCallback(event))
			continue;

			switch (event.type)
			{
				case SDL_EVENT_QUIT:
					OnQuitEvent();
					break;
				case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
					OnWindowResizeEvent();
					break;
				case SDL_EVENT_WINDOW_RESIZED:
				case SDL_EVENT_WINDOW_MINIMIZED:
				case SDL_EVENT_WINDOW_RESTORED:
				case SDL_EVENT_WINDOW_EXPOSED:
					RefreshWindowSizes();
					break;
				case SDL_EVENT_KEY_DOWN:
					OnKeyEvent(event.key.scancode, EKeyAction::Pressed);
					break;
				case SDL_EVENT_KEY_UP:
					OnKeyEvent(event.key.scancode, EKeyAction::Released);
					break;
				case SDL_EVENT_MOUSE_MOTION:
					OnMouseCursorEvent(event.motion.x, event.motion.y);
					break;
				case SDL_EVENT_MOUSE_WHEEL:
					OnMouseScrollEvent(event.wheel.y);
					break;
				case SDL_EVENT_MOUSE_BUTTON_DOWN:
					OnMouseButtonEvent(event.button.button, EMouseButtonAction::Pressed, event.button.x, event.button.y);
					break;
				case SDL_EVENT_MOUSE_BUTTON_UP:
					OnMouseButtonEvent(event.button.button, EMouseButtonAction::Released, event.button.x, event.button.y);
					break;
				default:
					break;
			}
		}
		return hadEvents;
	}

	void Platform::ShowWindow() const
	{
		if (!SDL_ShowWindow(m_window))
			throw std::runtime_error("Cannot show SDL window: " + std::string(SDL_GetError()));
		if (m_createInfo.windowMaximized && !m_createInfo.windowFullscreen)
			SDL_MaximizeWindow(m_window);
		RefreshWindowSizes();
	}

	void Platform::RefreshWindowSizes() const
	{
		if (!m_window)
			return;
		int32_t pixelW = 0, pixelH = 0;
		SDL_GetWindowSizeInPixels(m_window, &pixelW, &pixelH);
		int32_t logicalW = 0, logicalH = 0;
		SDL_GetWindowSize(m_window, &logicalW, &logicalH);
		m_windowWidth.store(pixelW, std::memory_order_release);
		m_windowHeight.store(pixelH, std::memory_order_release);
		m_windowLogicalWidth.store(logicalW, std::memory_order_release);
		m_windowLogicalHeight.store(logicalH, std::memory_order_release);
	}

	void Platform::SetWindowResized(const bool resized)
	{
		m_windowResized.store(resized, std::memory_order_release);
	}

	bool Platform::IsWindowResized() const
	{
		return m_windowResized.load(std::memory_order_acquire);
	}

	bool Platform::ConsumeWindowResized()
	{
		return m_windowResized.exchange(false, std::memory_order_acq_rel);
	}

	void Platform::RequestQuit()
	{
		m_running.store(false, std::memory_order_release);
	}

	auto Platform::GetWindowSize() const -> std::pair<int32_t, int32_t>
	{
		return {m_windowWidth.load(std::memory_order_acquire), m_windowHeight.load(std::memory_order_acquire)};
	}

	auto Platform::GetWindowLogicalSize() const -> std::pair<int32_t, int32_t>
	{
		return {m_windowLogicalWidth.load(std::memory_order_acquire), m_windowLogicalHeight.load(std::memory_order_acquire)};
	}

	void* Platform::GetWindow() const
	{
		return m_window;
	}

	bool Platform::IsRunning() const
	{
		return m_running.load(std::memory_order_acquire);
	}

	void Platform::SetEventCallback(const std::function<bool(const SDL_Event&)>& callback)
	{
		m_eventCallback = callback;
	}

	void Platform::ClearEventCallback()
	{
		m_eventCallback = nullptr;
	}

	void Platform::OnQuitEvent()
	{
		m_running.store(false, std::memory_order_release);
	}

	void Platform::OnWindowResizeEvent()
	{
		RefreshWindowSizes();
		m_windowResized.store(true, std::memory_order_release);
	}

	void Platform::OnKeyEvent(int32_t key, EKeyAction action)
	{
		LegacyInputManager::UpdateKey(key, action);
	}

	void Platform::OnMouseCursorEvent(const float xPos, const float yPos)
	{
		LegacyInputManager::UpdateMousePosition(xPos, yPos);
	}

	void Platform::OnMouseScrollEvent(const float yOffset)
	{
		LegacyInputManager::UpdateMouseScroll(yOffset);
	}

	void Platform::OnMouseButtonEvent(const int32_t button, const EMouseButtonAction action, const float xPos, const float yPos)
	{
		LegacyInputManager::UpdateMouseButton(button, action, xPos, yPos);
	}
}

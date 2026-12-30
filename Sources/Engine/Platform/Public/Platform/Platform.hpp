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
#include <atomic>
#include <functional>
#include <memory>
#include <string>

struct SDL_Window;
union SDL_Event;

namespace BetterThanNothing
{
	struct PlatformCreateInfo
	{
		std::string windowTitle;
		int32_t		windowWidth;
		int32_t		windowHeight;
		bool		windowFullscreen;
		bool		windowResizable;
		bool		windowMaximized = false;
	};

	class Platform
	{
	public:
		explicit Platform(const PlatformCreateInfo& createInfo);
		~Platform();

		Platform(const Platform&) = delete;
		Platform& operator=(const Platform&) = delete;
		Platform(Platform&&) = delete;
		Platform& operator=(Platform&&) = delete;

		static std::unique_ptr<Platform> Create(const PlatformCreateInfo& createInfo);
		static std::unique_ptr<Platform> Create(std::string windowTitle, int32_t windowWidth, int32_t windowHeight);

		bool PollEvents();

		void				ShowWindow() const;
		void				SetWindowResized(bool resized);
		[[nodiscard]] bool	IsWindowResized() const;
		[[nodiscard]] bool	ConsumeWindowResized();
		void				RequestQuit();
		[[nodiscard]] auto	GetWindowSize() const -> std::pair<int32_t, int32_t>;
		[[nodiscard]] auto	GetWindowLogicalSize() const -> std::pair<int32_t, int32_t>;
		[[nodiscard]] void* GetWindow() const;
		[[nodiscard]] bool	IsRunning() const;

		void SetEventCallback(const std::function<bool(const SDL_Event&)>& callback);
		void ClearEventCallback();

	protected:
		void RefreshWindowSizes() const;
		void OnQuitEvent();
		void OnWindowResizeEvent();
		void OnKeyEvent(int32_t key, EKeyAction action);
		void OnMouseCursorEvent(float xPos, float yPos);
		void OnMouseScrollEvent(float yOffset);
		void OnMouseButtonEvent(int32_t button, EMouseButtonAction action, float xPos, float yPos);

	private:
		const PlatformCreateInfo			  m_createInfo;
		SDL_Window*							  m_window;
		std::function<bool(const SDL_Event&)> m_eventCallback;
		std::atomic<bool>					  m_running{true};
		mutable std::atomic<int32_t>		  m_windowWidth{0};
		mutable std::atomic<int32_t>		  m_windowHeight{0};
		mutable std::atomic<int32_t>		  m_windowLogicalWidth{0};
		mutable std::atomic<int32_t>		  m_windowLogicalHeight{0};
		std::atomic<bool>					  m_windowResized{false};
	};
}

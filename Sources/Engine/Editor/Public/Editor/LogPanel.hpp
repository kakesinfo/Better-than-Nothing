/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "Panel.hpp"
#include <Common/Logger.hpp>
#include <deque>
#include <mutex>

namespace BetterThanNothing
{
	// Debug log panel (issue #60): captures Logger output via the log callback
	// and displays it in a dockable ImGui panel with color-coded levels,
	// auto-scroll, and level filtering.
	class LogPanel final : public Panel
	{
	public:
		explicit LogPanel();
		~LogPanel() override;

		void OnRender(Scene* scene) override;

	private:
		static constexpr size_t kMaxEntries = 500;

		void OnLogEntry(const LogEntry& entry);

		std::deque<LogEntry> m_entries;
		mutable std::mutex	 m_mutex;
		bool				 m_autoScroll = true;
		bool				 m_showDebug = false;
		bool				 m_showInfo = true;
		bool				 m_showSuccess = true;
		bool				 m_showWarning = true;
		bool				 m_showError = true;
	};
}

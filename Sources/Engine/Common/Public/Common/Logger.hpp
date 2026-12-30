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

// Undefine DEBUG macro that may be defined by external libraries (e.g. KTX-Software
// exports -DDEBUG as a public compile definition). Our DEBUG constant below would
// otherwise be expanded by the preprocessor and cause a syntax error.
#ifdef DEBUG
#undef DEBUG
#endif

#include <atomic>
#include <cstdint>
#include <format>
#include <functional>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>

namespace BetterThanNothing
{
	static constexpr uint8_t DEBUG = 0;
	static constexpr uint8_t INFO = 1;
	static constexpr uint8_t SUCCESS = 2;
	static constexpr uint8_t WARNING = 3;
	static constexpr uint8_t ERROR = 4;

	struct LogFormat
	{
		std::string_view	 format;
		std::source_location location;

		template <typename T>
		consteval LogFormat(const T& s, const std::source_location l = std::source_location::current()) : format(s), location(l)
		{}
	};

	// A single captured log entry (for in-editor log panel display).
	struct LogEntry
	{
		uint8_t		level = INFO;
		std::string timestamp;
		std::string source;
		std::string message;
	};

	class Logger
	{
	public:
		template <uint8_t Level, typename... Args>
		static void Log(const LogFormat arg, Args&&... args)
		{
			if (Level < s_currentLogLevel.load(std::memory_order_relaxed))
				return;
			Print(Level, arg.location, std::vformat(arg.format, std::make_format_args(args...)));
		}

		static void SetLogLevel(const uint8_t level) { s_currentLogLevel.store(level, std::memory_order_relaxed); }

		// Log capture callback — called for every printed message (in addition
		// to console output). Used by the editor LogPanel to display logs
		// in-game. The callback is invoked under the print mutex.
		using LogCallback = std::function<void(const LogEntry&)>;
		static void SetLogCallback(LogCallback callback);

	private:
		static std::string GetTimestamp();
		static std::string FormatSourceFile(const std::source_location& location);
		static std::string SanitizeMessage(std::string_view message);

		static void Print_Windows(uint8_t level, const std::string& levelStr, const std::source_location& location, std::string_view message);
		static void Print_Linux(uint8_t level, const std::string& levelStr, const std::source_location& location, std::string_view message);
		static void Print(uint8_t level, const std::source_location& location, std::string_view message);

		static std::atomic<uint8_t> s_currentLogLevel;
		static std::mutex			s_printMutex;
		static LogCallback			s_logCallback;
	};
}

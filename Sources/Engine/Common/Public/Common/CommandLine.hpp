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

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace BetterThanNothing
{
	// Minimal, dependency-free command-line argument parser.
	// Supports:
	//   --flag                  (boolean, presence = true)
	//   --option <value>        (single value)
	//   --option=<value>        (single value, equals syntax)
	// Unknown arguments produce a warning via the callback, not silent ignoring.
	class CommandLine
	{
	public:
		CommandLine() = default;
		CommandLine(int argc, const char* const* argv);

		void Parse(int argc, const char* const* argv);

		// Returns true if the flag was present (e.g. --fullscreen)
		[[nodiscard]] bool HasFlag(std::string_view name) const;

		// Returns the value for an option, or std::nullopt if not present.
		// Supports both "--option value" and "--option=value" syntax.
		[[nodiscard]] std::optional<std::string> GetOption(std::string_view name) const;

		// Typed helpers
		[[nodiscard]] std::optional<int>	   GetInt(std::string_view name) const;
		[[nodiscard]] std::optional<float>   GetFloat(std::string_view name) const;
		[[nodiscard]] std::optional<bool>	   GetBool(std::string_view name) const; // accepts on/off, true/false, 1/0
		[[nodiscard]] std::optional<std::string> GetString(std::string_view name) const;

		// Parse "x,y,z" into three floats. Returns false on malformed input.
		[[nodiscard]] static bool ParseVec3(std::string_view value, float& outX, float& outY, float& outZ);
		// Parse "yaw,pitch" into two floats. Returns false on malformed input.
		[[nodiscard]] static bool ParseVec2(std::string_view value, float& outX, float& outY);

		// All unrecognized arguments encountered during parsing.
		[[nodiscard]] const std::vector<std::string>& GetUnknownArguments() const { return m_unknownArgs; }

		// Print a formatted help message listing all recognized options.
		static void PrintHelp();

	private:
		std::vector<std::string> m_args;
		std::vector<std::string> m_unknownArgs;
	};
}

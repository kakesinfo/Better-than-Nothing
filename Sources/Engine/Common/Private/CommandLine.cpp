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

#include <Common/CommandLine.hpp>
#include <Common/Logger.hpp>

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace BetterThanNothing
{
	namespace
	{
		// List of all recognized option names (flags and valued options).
		// Used to detect unknown arguments and to print help.
		constexpr std::string_view kKnownOptions[] = {
			// Help
			"help",
			// Camera
			"camera-position",
			"camera-rotation",
			"camera-fov",
			"camera-exposure",
			"camera-aperture",
			"camera-shutter",
			"camera-iso",
			// Window
			"width",
			"height",
			"fullscreen",
			"vsync",
			// Render toggles
			"no-taa",
			"no-rt-shadows",
			"no-bloom",
			"no-grass",
			"no-clouds",
			"no-water-reflection",
			"no-water-refraction",
			"no-sss",
			"no-light-tiling",
			// Capture / benchmark
			"screenshot",
			"frames",
			// Debug
			"validation",
			"stress-lights",
			"stress-light-cd",
			"water-heightfield",
		};

		bool IsKnownOption(std::string_view name)
		{
			return std::ranges::find(kKnownOptions, name) != std::end(kKnownOptions);
		}

		// Strips the leading "--" prefix from an argument, if present.
		std::string_view StripPrefix(std::string_view arg)
		{
			if (arg.starts_with("--"))
				return arg.substr(2);
			return arg;
		}
	}

	CommandLine::CommandLine(int argc, const char* const* argv)
	{
		Parse(argc, argv);
	}

	void CommandLine::Parse(int argc, const char* const* argv)
	{
		m_args.clear();
		m_unknownArgs.clear();

		for (int i = 1; i < argc; ++i) // skip argv[0] (program name)
		{
			std::string_view arg = argv[i];

			if (!arg.starts_with("--"))
			{
				m_unknownArgs.emplace_back(arg);
				continue;
			}

			std::string_view stripped = StripPrefix(arg);

			// Check for --option=value syntax
			const size_t eqPos = stripped.find('=');
			if (eqPos != std::string_view::npos)
			{
				const std::string_view name = stripped.substr(0, eqPos);
				if (!IsKnownOption(name))
				{
					m_unknownArgs.emplace_back(arg);
					continue;
				}
				m_args.emplace_back(arg);
				continue;
			}

			if (!IsKnownOption(stripped))
			{
				m_unknownArgs.emplace_back(arg);
				continue;
			}

			m_args.emplace_back(arg);

			// If the next argument doesn't start with "--", it's the value for this option.
			// We store them as separate entries; GetOption will handle pairing.
			if (i + 1 < argc)
			{
				std::string_view next = argv[i + 1];
				if (!next.starts_with("--"))
				{
					m_args.emplace_back(next);
					++i;
				}
			}
		}

		// Warn about unknown arguments
		for (const auto& unknown : m_unknownArgs)
			Logger::Log<WARNING>("Unknown command-line argument: {}", unknown);
	}

	bool CommandLine::HasFlag(std::string_view name) const
	{
		const std::string prefixed = "--" + std::string(name);
		return std::ranges::find(m_args, prefixed) != m_args.end();
	}

	std::optional<std::string> CommandLine::GetOption(std::string_view name) const
	{
		const std::string prefixed = "--" + std::string(name);
		const std::string prefixedEq = prefixed + "=";

		for (size_t i = 0; i < m_args.size(); ++i)
		{
			const std::string& arg = m_args[i];

			// --option=value syntax
			if (arg.starts_with(prefixedEq))
				return arg.substr(prefixedEq.size());

			// --option value syntax (value is the next entry)
			if (arg == prefixed && i + 1 < m_args.size())
			{
				const std::string& next = m_args[i + 1];
				// Make sure the next entry is not another option
				if (!next.starts_with("--"))
					return next;
			}
		}

		return std::nullopt;
	}

	std::optional<int> CommandLine::GetInt(std::string_view name) const
	{
		const auto opt = GetOption(name);
		if (!opt)
			return std::nullopt;

		int result = 0;
		const char* begin = opt->data();
		const char* end = begin + opt->size();
		const auto [ptr, ec] = std::from_chars(begin, end, result);
		if (ec != std::errc{} || ptr != end)
		{
			Logger::Log<WARNING>("Invalid integer value for --{}: '{}'", name, *opt);
			return std::nullopt;
		}
		return result;
	}

	std::optional<float> CommandLine::GetFloat(std::string_view name) const
	{
		const auto opt = GetOption(name);
		if (!opt)
			return std::nullopt;

		char* endPtr = nullptr;
		const float result = std::strtof(opt->c_str(), &endPtr);
		if (endPtr == opt->c_str() || *endPtr != '\0')
		{
			Logger::Log<WARNING>("Invalid float value for --{}: '{}'", name, *opt);
			return std::nullopt;
		}
		return result;
	}

	std::optional<bool> CommandLine::GetBool(std::string_view name) const
	{
		const auto opt = GetOption(name);
		if (!opt)
			return std::nullopt;

		std::string lower = *opt;
		std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

		if (lower == "on" || lower == "true" || lower == "1")
			return true;
		if (lower == "off" || lower == "false" || lower == "0")
			return false;

		Logger::Log<WARNING>("Invalid boolean value for --{}: '{}' (expected on/off, true/false, 1/0)", name, *opt);
		return std::nullopt;
	}

	std::optional<std::string> CommandLine::GetString(std::string_view name) const
	{
		return GetOption(name);
	}

	bool CommandLine::ParseVec3(std::string_view value, float& outX, float& outY, float& outZ)
	{
		// Expected format: "x,y,z"
		const size_t firstComma = value.find(',');
		if (firstComma == std::string_view::npos)
			return false;

		const size_t secondComma = value.find(',', firstComma + 1);
		if (secondComma == std::string_view::npos)
			return false;

		const std::string_view xStr = value.substr(0, firstComma);
		const std::string_view yStr = value.substr(firstComma + 1, secondComma - firstComma - 1);
		const std::string_view zStr = value.substr(secondComma + 1);

		auto parseFloat = [](std::string_view str, float& out) -> bool {
			// Copy to a null-terminated buffer for strtof
			char buf[64];
			if (str.size() >= sizeof(buf))
				return false;
			std::memcpy(buf, str.data(), str.size());
			buf[str.size()] = '\0';

			char* endPtr = nullptr;
			out = std::strtof(buf, &endPtr);
			return endPtr != buf && *endPtr == '\0';
		};

		return parseFloat(xStr, outX) && parseFloat(yStr, outY) && parseFloat(zStr, outZ);
	}

	bool CommandLine::ParseVec2(std::string_view value, float& outX, float& outY)
	{
		const size_t comma = value.find(',');
		if (comma == std::string_view::npos)
			return false;

		const std::string_view xStr = value.substr(0, comma);
		const std::string_view yStr = value.substr(comma + 1);

		auto parseFloat = [](std::string_view str, float& out) -> bool {
			char buf[64];
			if (str.size() >= sizeof(buf))
				return false;
			std::memcpy(buf, str.data(), str.size());
			buf[str.size()] = '\0';

			char* endPtr = nullptr;
			out = std::strtof(buf, &endPtr);
			return endPtr != buf && *endPtr == '\0';
		};

		return parseFloat(xStr, outX) && parseFloat(yStr, outY);
	}

	void CommandLine::PrintHelp()
	{
		std::printf(
			"Better Than Nothing - Command-line options\n"
			"\n"
			"Usage: ./Runtime [options]\n"
			"\n"
			"Camera:\n"
			"  --camera-position <x,y,z>     Camera position (e.g. 44,16,34)\n"
			"  --camera-rotation <yaw,pitch> Camera rotation in degrees (e.g. 42,-15)\n"
			"  --camera-fov <degrees>        Camera field of view (e.g. 55)\n"
			"  --camera-exposure <ev>        Exposure compensation in EV\n"
			"  --camera-aperture <f>         Physical camera aperture (e.g. 11.0)\n"
			"  --camera-shutter <seconds>    Physical camera shutter speed (e.g. 0.008)\n"
			"  --camera-iso <iso>            Physical camera ISO (e.g. 100)\n"
			"\n"
			"Window:\n"
			"  --width <px>                  Window width  (default: 1280)\n"
			"  --height <px>                 Window height (default: 720)\n"
			"  --fullscreen                  Start in fullscreen mode\n"
			"  --vsync <on|off>              Enable or disable VSync\n"
			"\n"
			"Render toggles:\n"
			"  --no-taa                      Disable TAA\n"
			"  --no-rt-shadows               Disable ray-traced shadows\n"
			"  --no-bloom                    Disable bloom\n"
			"  --no-grass                    Disable procedural grass\n"
			"  --no-clouds                   Disable clouds\n"
			"  --no-water-reflection         Disable water planar reflections\n"
			"  --no-water-refraction         Disable water refraction\n"
			"  --no-sss                      Disable screen-space shadows\n"
			"  --no-light-tiling             Disable light tiling\n"
			"\n"
			"Capture / benchmark:\n"
			"  --screenshot <path>           Render N frames, save screenshot, then exit\n"
			"  --frames <N>                  Number of frames to render (with --screenshot)\n"
			"\n"
			"Debug:\n"
			"  --validation                  Enable Vulkan validation layers\n"
			"  --stress-lights <N>           Spawn N point lights for stress testing\n"
			"  --stress-light-cd <cd>        Per-light candela for stress test\n"
			"  --water-heightfield           Enable water heightfield prototype\n"
			"\n"
			"Other:\n"
			"  --help                        Show this help message\n"
		);
	}
}

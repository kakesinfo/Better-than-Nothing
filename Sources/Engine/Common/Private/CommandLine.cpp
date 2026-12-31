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
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace BetterThanNothing
{
	namespace
	{
		struct OptionSpec
		{
			std::string_view name;
			bool			 takesValue;
		};

		// List of all recognized options. Pure boolean flags have takesValue=false;
		// options expecting a value have takesValue=true. Only value-options consume
		// the following token, so a flag never swallows the next argument.
		constexpr OptionSpec kKnownOptions[] = {
			// Help
			{"help", false},
			// Camera
			{"camera-position", true},
			{"camera-rotation", true},
			{"camera-fov", true},
			{"camera-exposure", true},
			{"camera-aperture", true},
			{"camera-shutter", true},
			{"camera-iso", true},
			// Window
			{"width", true},
			{"height", true},
			{"fullscreen", false},
			{"vsync", true},
			// Render toggles
			{"no-taa", false},
			{"no-rt-shadows", false},
			{"no-bloom", false},
			{"no-grass", false},
			{"no-clouds", false},
			{"no-water-reflection", false},
			{"no-water-refraction", false},
			{"no-sss", false},
			{"no-light-tiling", false},
			{"no-uber-buffers", false},
			{"no-mdi", false},
			{"no-instancing", false},
			{"no-gpu-culling", false},
			// Benchmark
			{"frames", true},
			{"target-fps", true},
			// Simulation clock (issue #42)
			{"fixed-dt", true},
			{"max-frame-time", true},
			{"max-substeps", true},
			{"no-interpolation", false},
			// Determinism / RNG (issue #31)
			{"seed", true},
			{"deterministic", false},
			// Debug
			{"validation", false},
			{"no-validation", false},
			{"validate-gpu-culling", false},
			{"stress-lights", true},
			{"stress-light-cd", true},
			{"water-heightfield", false},
		};

		const OptionSpec* FindOptionSpec(std::string_view name)
		{
			for (const auto& spec : kKnownOptions)
			{
				if (spec.name == name)
					return &spec;
			}
			return nullptr;
		}

		// Strict float parsing: no leading whitespace, no trailing garbage,
		// no locale dependency, and non-finite values (nan/inf) are rejected.
		bool ParseFloat(std::string_view str, float& out)
		{
			if (str.empty())
				return false;

			const char* begin = str.data();
			const char* end = begin + str.size();
			const auto [ptr, ec] = std::from_chars(begin, end, out, std::chars_format::general);
			if (ec != std::errc{} || ptr != end)
				return false;

			return std::isfinite(out);
		}
	}

	CommandLine::CommandLine(int argc, const char* const* argv)
	{
		Parse(argc, argv);
	}

	void CommandLine::Parse(int argc, const char* const* argv)
	{
		m_options.clear();
		m_flags.clear();
		m_unknownArgs.clear();

		for (int i = 1; i < argc; ++i) // skip argv[0] (program name)
		{
			const std::string_view arg = argv[i];

			if (!arg.starts_with("--"))
			{
				m_unknownArgs.emplace_back(arg);
				continue;
			}

			const std::string_view stripped = arg.substr(2);
			const size_t		   eqPos = stripped.find('=');
			const std::string_view name = stripped.substr(0, eqPos); // npos -> whole string

			const OptionSpec* spec = FindOptionSpec(name);
			if (!spec)
			{
				m_unknownArgs.emplace_back(arg);
				continue;
			}

			if (eqPos != std::string_view::npos)
			{
				// --name=value syntax
				const std::string_view value = stripped.substr(eqPos + 1);

				if (!spec->takesValue)
				{
					Logger::Log<WARNING>("Flag '--{}' does not take a value (got '{}')", name, value);
					continue;
				}
				if (value.empty())
				{
					Logger::Log<WARNING>("Option '--{}' requires a non-empty value", name);
					continue;
				}

				m_options[std::string(name)] = std::string(value); // last occurrence wins
				continue;
			}

			if (!spec->takesValue)
			{
				m_flags.emplace(std::string(name));
				continue;
			}

			// --name value syntax: only value-options consume the next token,
			// and only if it does not look like another option.
			if (i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--"))
			{
				m_options[std::string(name)] = argv[i + 1]; // last occurrence wins
				++i;
			}
			else
			{
				Logger::Log<WARNING>("Option '--{}' requires a value", name);
			}
		}

		for (const auto& unknown : m_unknownArgs)
			Logger::Log<WARNING>("Unknown command-line argument: {}", unknown);
	}

	bool CommandLine::HasFlag(std::string_view name) const
	{
		const std::string key(name);
		return m_flags.contains(key) || m_options.contains(key);
	}

	std::optional<std::string> CommandLine::GetOption(std::string_view name) const
	{
		const auto it = m_options.find(std::string(name));
		if (it == m_options.end())
			return std::nullopt;
		return it->second;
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

	std::optional<uint64_t> CommandLine::GetUInt64(std::string_view name) const
	{
		const auto opt = GetOption(name);
		if (!opt)
			return std::nullopt;

		uint64_t	result = 0;
		const char* begin = opt->data();
		const char* end = begin + opt->size();
		const auto [ptr, ec] = std::from_chars(begin, end, result);
		if (ec != std::errc{} || ptr != end)
		{
			Logger::Log<WARNING>("Invalid unsigned 64-bit integer value for --{}: '{}'", name, *opt);
			return std::nullopt;
		}
		return result;
	}

	std::optional<float> CommandLine::GetFloat(std::string_view name) const
	{
		const auto opt = GetOption(name);
		if (!opt)
			return std::nullopt;

		float result = 0.0f;
		if (!ParseFloat(*opt, result))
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
		// Expected format: "x,y,z" (exactly three components)
		const size_t firstComma = value.find(',');
		if (firstComma == std::string_view::npos)
			return false;

		const size_t secondComma = value.find(',', firstComma + 1);
		if (secondComma == std::string_view::npos)
			return false;

		if (value.find(',', secondComma + 1) != std::string_view::npos)
			return false; // extra component: "1,2,3,4"

		return ParseFloat(value.substr(0, firstComma), outX)
			&& ParseFloat(value.substr(firstComma + 1, secondComma - firstComma - 1), outY)
			&& ParseFloat(value.substr(secondComma + 1), outZ);
	}

	bool CommandLine::ParseVec2(std::string_view value, float& outX, float& outY)
	{
		// Expected format: "x,y" (exactly two components)
		const size_t comma = value.find(',');
		if (comma == std::string_view::npos)
			return false;

		if (value.find(',', comma + 1) != std::string_view::npos)
			return false; // extra component: "1,2,3"

		return ParseFloat(value.substr(0, comma), outX)
			&& ParseFloat(value.substr(comma + 1), outY);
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
			"  --camera-fov <degrees>        Camera field of view, in (0, 180) (e.g. 55)\n"
			"  --camera-exposure <ev>        Exposure compensation in EV\n"
			"  --camera-aperture <f>         Physical camera aperture > 0 (e.g. 11.0)\n"
			"  --camera-shutter <seconds>    Physical camera shutter speed > 0 (e.g. 0.008)\n"
			"  --camera-iso <iso>            Physical camera ISO > 0 (e.g. 100)\n"
			"\n"
			"Window:\n"
			"  --width <px>                  Window width > 0  (default: 1280)\n"
			"  --height <px>                 Window height > 0 (default: 720)\n"
			"  --fullscreen                  Start in fullscreen mode\n"
			"  --vsync <on|off>              Enable or disable VSync (default: on)\n"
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
			"  --no-uber-buffers             Disable uber vertex/index buffers (use per-mesh buffers)\n"
			"  --no-mdi                      Disable multi-draw indirect (use per-packet indirect draws)\n"
			"  --no-instancing               Disable instanced rendering for repeated scene objects\n"
			"  --no-gpu-culling              Disable GPU-driven culling (fall back to CPU frustum culling)\n"
			"\n"
			"Benchmark:\n"
			"  --frames <N>                  Render N frames then exit (N > 0)\n"
			"  --target-fps <N>              Render thread FPS cap (>= 0, 0 = VSync only)\n"
			"\n"
			"Simulation:\n"
			"  --fixed-dt <seconds>          Fixed simulation timestep > 0 (default: 1/60)\n"
			"  --max-frame-time <seconds>    Max accumulated frame time > 0 (default: 0.25)\n"
			"  --max-substeps <N>            Max simulation substeps per frame > 0 (default: 8)\n"
			"  --no-interpolation            Disable render state interpolation (alpha = 1)\n"
			"\n"
			"Determinism:\n"
			"  --seed <uint64>               Override master RNG seed (decimal uint64)\n"
			"  --deterministic               Force JobSystem to 1 worker (ParallelFor runs sequentially on caller)\n"
			"\n"
			"Debug:\n"
			"  --validation                  Force-enable Vulkan validation layers\n"
			"  --no-validation               Force-disable Vulkan validation layers\n"
			"  --validate-gpu-culling        Compare GPU culling visibility against CPU frustum culling\n"
			"  --stress-lights <N>           Spawn N point lights for stress testing\n"
			"  --stress-light-cd <cd>        Per-light candela for stress test\n"
			"  --water-heightfield           Enable water heightfield prototype\n"
			"\n"
			"Other:\n"
			"  --help                        Show this help message\n"
		);
	}
}

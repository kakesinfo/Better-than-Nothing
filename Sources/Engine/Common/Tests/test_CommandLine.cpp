#include <Common/CommandLine.hpp>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	// Helper to build a fake argv array from a vector of strings
	struct FakeArgv
	{
		std::vector<std::string> storage;
		std::vector<const char*> argv;

		FakeArgv(std::initializer_list<const char*> args)
		{
			storage.emplace_back("program");
			for (const char* arg : args)
				storage.emplace_back(arg);
			for (const auto& s : storage)
				argv.push_back(s.c_str());
		}

		int argc() const { return static_cast<int>(argv.size()); }
		const char* const* data() { return argv.data(); }
	};
}

TEST(CommandLineTest, ParsesFlagPresence)
{
	FakeArgv args{"--fullscreen", "--no-taa", "--validation"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_TRUE(cmd.HasFlag("fullscreen"));
	EXPECT_TRUE(cmd.HasFlag("no-taa"));
	EXPECT_TRUE(cmd.HasFlag("validation"));
	EXPECT_FALSE(cmd.HasFlag("help"));
	EXPECT_FALSE(cmd.HasFlag("width"));
}

TEST(CommandLineTest, ParsesOptionWithSeparateValue)
{
	FakeArgv args{"--width", "1920", "--height", "1080"};
	CommandLine cmd(args.argc(), args.data());

	const auto w = cmd.GetInt("width");
	const auto h = cmd.GetInt("height");

	ASSERT_TRUE(w.has_value());
	ASSERT_TRUE(h.has_value());
	EXPECT_EQ(*w, 1920);
	EXPECT_EQ(*h, 1080);
}

TEST(CommandLineTest, ParsesOptionWithEqualsValue)
{
	FakeArgv args{"--width=1920", "--camera-fov=75.5"};
	CommandLine cmd(args.argc(), args.data());

	const auto w = cmd.GetInt("width");
	const auto fov = cmd.GetFloat("camera-fov");

	ASSERT_TRUE(w.has_value());
	ASSERT_TRUE(fov.has_value());
	EXPECT_EQ(*w, 1920);
	EXPECT_FLOAT_EQ(*fov, 75.5f);
}

TEST(CommandLineTest, ParsesCameraPosition)
{
	FakeArgv args{"--camera-position", "36,35,38"};
	CommandLine cmd(args.argc(), args.data());

	const auto posStr = cmd.GetString("camera-position");
	ASSERT_TRUE(posStr.has_value());

	float x, y, z;
	ASSERT_TRUE(CommandLine::ParseVec3(*posStr, x, y, z));
	EXPECT_FLOAT_EQ(x, 36.0f);
	EXPECT_FLOAT_EQ(y, 35.0f);
	EXPECT_FLOAT_EQ(z, 38.0f);
}

TEST(CommandLineTest, ParsesCameraRotation)
{
	FakeArgv args{"--camera-rotation", "42,-89"};
	CommandLine cmd(args.argc(), args.data());

	const auto rotStr = cmd.GetString("camera-rotation");
	ASSERT_TRUE(rotStr.has_value());

	float yaw, pitch;
	ASSERT_TRUE(CommandLine::ParseVec2(*rotStr, yaw, pitch));
	EXPECT_FLOAT_EQ(yaw, 42.0f);
	EXPECT_FLOAT_EQ(pitch, -89.0f);
}

TEST(CommandLineTest, ParsesNegativeFloats)
{
	FakeArgv args{"--camera-exposure", "-1.5"};
	CommandLine cmd(args.argc(), args.data());

	const auto ev = cmd.GetFloat("camera-exposure");
	ASSERT_TRUE(ev.has_value());
	EXPECT_FLOAT_EQ(*ev, -1.5f);
}

TEST(CommandLineTest, ParsesBoolValues)
{
	FakeArgv args{"--vsync", "off", "--no-uber-buffers"};
	CommandLine cmd(args.argc(), args.data());

	const auto vsync = cmd.GetBool("vsync");
	ASSERT_TRUE(vsync.has_value());
	EXPECT_FALSE(*vsync);
	EXPECT_TRUE(cmd.HasFlag("no-uber-buffers"));
	EXPECT_TRUE(cmd.GetUnknownArguments().empty());
}

TEST(CommandLineTest, BoolAcceptsMultipleFormats)
{
	{
		FakeArgv args{"--vsync", "on"};
		CommandLine cmd(args.argc(), args.data());
		const auto v = cmd.GetBool("vsync");
		ASSERT_TRUE(v.has_value());
		EXPECT_TRUE(*v);
	}
	{
		FakeArgv args{"--vsync", "true"};
		CommandLine cmd(args.argc(), args.data());
		const auto v = cmd.GetBool("vsync");
		ASSERT_TRUE(v.has_value());
		EXPECT_TRUE(*v);
	}
	{
		FakeArgv args{"--vsync", "0"};
		CommandLine cmd(args.argc(), args.data());
		const auto v = cmd.GetBool("vsync");
		ASSERT_TRUE(v.has_value());
		EXPECT_FALSE(*v);
	}
}

TEST(CommandLineTest, UnknownArgumentsAreReported)
{
	FakeArgv args{"--unknown-flag", "--another-unknown", "value", "--width", "800"};
	CommandLine cmd(args.argc(), args.data());

	const auto& unknown = cmd.GetUnknownArguments();
	ASSERT_EQ(unknown.size(), 3u);
	EXPECT_EQ(unknown[0], "--unknown-flag");
	EXPECT_EQ(unknown[1], "--another-unknown");
	EXPECT_EQ(unknown[2], "value");

	// Known argument should still work
	const auto w = cmd.GetInt("width");
	ASSERT_TRUE(w.has_value());
	EXPECT_EQ(*w, 800);
}

TEST(CommandLineTest, MissingOptionReturnsNullopt)
{
	FakeArgv args{"--width", "800"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.GetInt("height").has_value());
	EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	EXPECT_FALSE(cmd.GetString("frames").has_value());
	EXPECT_FALSE(cmd.HasFlag("fullscreen"));
}

TEST(CommandLineTest, InvalidIntegerReturnsNullopt)
{
	FakeArgv args{"--width", "not_a_number"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.GetInt("width").has_value());
}

TEST(CommandLineTest, InvalidFloatReturnsNullopt)
{
	FakeArgv args{"--camera-fov", "abc"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
}

TEST(CommandLineTest, ParseVec3RejectsMalformedInput)
{
	float x, y, z;

	EXPECT_FALSE(CommandLine::ParseVec3("1,2", x, y, z));
	EXPECT_FALSE(CommandLine::ParseVec3("1,2,3,4", x, y, z));
	EXPECT_FALSE(CommandLine::ParseVec3("a,b,c", x, y, z));
	EXPECT_FALSE(CommandLine::ParseVec3("", x, y, z));
	EXPECT_FALSE(CommandLine::ParseVec3("1.5,2.5", x, y, z));
	EXPECT_FALSE(CommandLine::ParseVec3("1,2,", x, y, z));   // trailing comma
	EXPECT_FALSE(CommandLine::ParseVec3("1,2,3,", x, y, z)); // trailing comma
	EXPECT_FALSE(CommandLine::ParseVec3(",2,3", x, y, z));   // empty component
}

TEST(CommandLineTest, ParseVec3AcceptsValidInput)
{
	float x, y, z;

	ASSERT_TRUE(CommandLine::ParseVec3("1.5,2.5,3.5", x, y, z));
	EXPECT_FLOAT_EQ(x, 1.5f);
	EXPECT_FLOAT_EQ(y, 2.5f);
	EXPECT_FLOAT_EQ(z, 3.5f);

	ASSERT_TRUE(CommandLine::ParseVec3("-1,-2,-3", x, y, z));
	EXPECT_FLOAT_EQ(x, -1.0f);
	EXPECT_FLOAT_EQ(y, -2.0f);
	EXPECT_FLOAT_EQ(z, -3.0f);

	ASSERT_TRUE(CommandLine::ParseVec3("0,0,0", x, y, z));
	EXPECT_FLOAT_EQ(x, 0.0f);
	EXPECT_FLOAT_EQ(y, 0.0f);
	EXPECT_FLOAT_EQ(z, 0.0f);
}

TEST(CommandLineTest, ParseVec2RejectsMalformedInput)
{
	float x, y;

	EXPECT_FALSE(CommandLine::ParseVec2("1", x, y));
	EXPECT_FALSE(CommandLine::ParseVec2("a,b", x, y));
	EXPECT_FALSE(CommandLine::ParseVec2("", x, y));
	EXPECT_FALSE(CommandLine::ParseVec2("1,2,3", x, y)); // extra component
	EXPECT_FALSE(CommandLine::ParseVec2("1,2,", x, y));  // trailing comma
	EXPECT_FALSE(CommandLine::ParseVec2("1,", x, y));    // empty component
	EXPECT_FALSE(CommandLine::ParseVec2(",2", x, y));    // empty component
}

TEST(CommandLineTest, ParseVec2AcceptsValidInput)
{
	float x, y;

	ASSERT_TRUE(CommandLine::ParseVec2("42,-15", x, y));
	EXPECT_FLOAT_EQ(x, 42.0f);
	EXPECT_FLOAT_EQ(y, -15.0f);

	ASSERT_TRUE(CommandLine::ParseVec2("0.5,0.25", x, y));
	EXPECT_FLOAT_EQ(x, 0.5f);
	EXPECT_FLOAT_EQ(y, 0.25f);
}

TEST(CommandLineTest, EmptyCommandLineHasNoArgs)
{
	FakeArgv args{};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.HasFlag("help"));
	EXPECT_FALSE(cmd.GetInt("width").has_value());
	EXPECT_TRUE(cmd.GetUnknownArguments().empty());
}

TEST(CommandLineTest, SkipsProgramName)
{
	// argv[0] is the program name and should be skipped
	FakeArgv args{"--help"};
	CommandLine cmd(args.argc(), args.data());

	// --help should be parsed (it's at index 1, program is at index 0)
	EXPECT_TRUE(cmd.HasFlag("help"));
}

TEST(CommandLineTest, MixedFlagsAndOptions)
{
	FakeArgv args{
		"--camera-position", "36,35,38",
		"--camera-rotation", "42,-89",
		"--no-taa",
		"--width", "1920",
		"--height", "1080",
		"--frames", "120"
	};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_TRUE(cmd.HasFlag("no-taa"));

	const auto pos = cmd.GetString("camera-position");
	ASSERT_TRUE(pos.has_value());
	EXPECT_EQ(*pos, "36,35,38");

	const auto rot = cmd.GetString("camera-rotation");
	ASSERT_TRUE(rot.has_value());
	EXPECT_EQ(*rot, "42,-89");

	const auto w = cmd.GetInt("width");
	ASSERT_TRUE(w.has_value());
	EXPECT_EQ(*w, 1920);

	const auto h = cmd.GetInt("height");
	ASSERT_TRUE(h.has_value());
	EXPECT_EQ(*h, 1080);

	const auto frames = cmd.GetInt("frames");
	ASSERT_TRUE(frames.has_value());
	EXPECT_EQ(*frames, 120);

	EXPECT_TRUE(cmd.GetUnknownArguments().empty());
}

// ---------------------------------------------------------------------------
// Regression tests for review findings
// ---------------------------------------------------------------------------

TEST(CommandLineTest, BooleanFlagDoesNotSwallowNextArgument)
{
	// A pure flag must not consume the following token: it should be
	// reported as unknown instead of being eaten as the flag's "value".
	FakeArgv args{"--fullscreen", "unexpected"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_TRUE(cmd.HasFlag("fullscreen"));
	const auto& unknown = cmd.GetUnknownArguments();
	ASSERT_EQ(unknown.size(), 1u);
	EXPECT_EQ(unknown[0], "unexpected");
}

TEST(CommandLineTest, LastOccurrenceWins)
{
	{
		FakeArgv args{"--width", "800", "--width", "1920"};
		CommandLine cmd(args.argc(), args.data());
		const auto w = cmd.GetInt("width");
		ASSERT_TRUE(w.has_value());
		EXPECT_EQ(*w, 1920);
	}
	{
		FakeArgv args{"--width=800", "--width=1920"};
		CommandLine cmd(args.argc(), args.data());
		const auto w = cmd.GetInt("width");
		ASSERT_TRUE(w.has_value());
		EXPECT_EQ(*w, 1920);
	}
	{
		// Mixed syntaxes
		FakeArgv args{"--width", "800", "--width=1920"};
		CommandLine cmd(args.argc(), args.data());
		const auto w = cmd.GetInt("width");
		ASSERT_TRUE(w.has_value());
		EXPECT_EQ(*w, 1920);
	}
}

TEST(CommandLineTest, ValueOptionWithoutValueIsNotRegistered)
{
	// Trailing option with no value
	{
		FakeArgv args{"--width"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetInt("width").has_value());
		EXPECT_TRUE(cmd.GetUnknownArguments().empty()); // known option, just misused
	}
	// Followed by another option: must not swallow it
	{
		FakeArgv args{"--width", "--height", "720"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetInt("width").has_value());
		const auto h = cmd.GetInt("height");
		ASSERT_TRUE(h.has_value());
		EXPECT_EQ(*h, 720);
	}
}

TEST(CommandLineTest, EmptyEqualsValueIsRejected)
{
	FakeArgv args{"--width=", "--frames="};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.GetInt("width").has_value());
	EXPECT_FALSE(cmd.GetInt("frames").has_value());
	EXPECT_TRUE(cmd.GetUnknownArguments().empty()); // known options, just misused
}

TEST(CommandLineTest, BooleanFlagWithEqualsValueIsRejected)
{
	// A pure flag must not accept =value (e.g. --fullscreen=false must not
	// silently enable fullscreen).
	FakeArgv args{"--fullscreen=false"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.HasFlag("fullscreen"));
	EXPECT_TRUE(cmd.GetUnknownArguments().empty()); // known option, just misused
}

TEST(CommandLineTest, NonFiniteFloatsAreRejected)
{
	{
		FakeArgv args{"--camera-fov", "nan"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}
	{
		FakeArgv args{"--camera-fov", "inf"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}
	{
		FakeArgv args{"--camera-fov", "-inf"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}
	{
		FakeArgv args{"--camera-fov", "1e999"}; // overflows to inf
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}

	float x, y, z;
	EXPECT_FALSE(CommandLine::ParseVec2("nan,1", x, y));
	EXPECT_FALSE(CommandLine::ParseVec2("1,inf", x, y));
	EXPECT_FALSE(CommandLine::ParseVec3("1,nan,3", x, y, z));
	EXPECT_FALSE(CommandLine::ParseVec3("1,2,-inf", x, y, z));
}

TEST(CommandLineTest, FloatRejectsLeadingWhitespaceAndTrailingGarbage)
{
	{
		FakeArgv args{"--camera-fov", " 1.5"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}
	{
		FakeArgv args{"--camera-fov", "1.5 "};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}
	{
		FakeArgv args{"--camera-fov", "1.5f"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetFloat("camera-fov").has_value());
	}

	float x, y;
	EXPECT_FALSE(CommandLine::ParseVec2(" 1,2", x, y));
	EXPECT_FALSE(CommandLine::ParseVec2("1,2 ", x, y));
}

TEST(CommandLineTest, HasFlagIsTrueForValuedOptionsToo)
{
	// Consistency: an option provided with a value still counts as "provided",
	// regardless of which syntax was used.
	{
		FakeArgv args{"--width", "1920"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_TRUE(cmd.HasFlag("width"));
	}
	{
		FakeArgv args{"--width=1920"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_TRUE(cmd.HasFlag("width"));
	}
}

TEST(CommandLineTest, ScreenshotOptionIsNoLongerRecognized)
{
	// --screenshot was removed from this PR (never implemented capture).
	// It must be reported as unknown rather than silently accepted.
	FakeArgv args{"--screenshot", "repro.png"};
	CommandLine cmd(args.argc(), args.data());

	EXPECT_FALSE(cmd.HasFlag("screenshot"));
	EXPECT_FALSE(cmd.GetString("screenshot").has_value());
	const auto& unknown = cmd.GetUnknownArguments();
	ASSERT_EQ(unknown.size(), 2u);
	EXPECT_EQ(unknown[0], "--screenshot");
	EXPECT_EQ(unknown[1], "repro.png");
}

TEST(CommandLineTest, ParsesFixedTimestepOptions)
{
	FakeArgv args{"--fixed-dt", "0.008333", "--max-frame-time=0.2", "--max-substeps", "6", "--target-fps", "120", "--no-interpolation"};
	CommandLine cmd(args.argc(), args.data());

	ASSERT_TRUE(cmd.GetFloat("fixed-dt").has_value());
	EXPECT_NEAR(*cmd.GetFloat("fixed-dt"), 0.008333f, 1e-6f);
	ASSERT_TRUE(cmd.GetFloat("max-frame-time").has_value());
	EXPECT_FLOAT_EQ(*cmd.GetFloat("max-frame-time"), 0.2f);
	ASSERT_TRUE(cmd.GetInt("max-substeps").has_value());
	EXPECT_EQ(*cmd.GetInt("max-substeps"), 6);
	ASSERT_TRUE(cmd.GetInt("target-fps").has_value());
	EXPECT_EQ(*cmd.GetInt("target-fps"), 120);
	EXPECT_TRUE(cmd.HasFlag("no-interpolation"));
	EXPECT_TRUE(cmd.GetUnknownArguments().empty());
}

TEST(CommandLineTest, ParsesSeedAndDeterministicOptions)
{
	{
		FakeArgv	args{"--seed", "18446744073709551615", "--deterministic"};
		CommandLine cmd(args.argc(), args.data());

		const auto seed = cmd.GetUInt64("seed");
		ASSERT_TRUE(seed.has_value());
		EXPECT_EQ(*seed, 18446744073709551615ull);
		EXPECT_TRUE(cmd.HasFlag("deterministic"));
		EXPECT_TRUE(cmd.GetUnknownArguments().empty());
	}
	{
		FakeArgv	args{"--seed=0"};
		CommandLine cmd(args.argc(), args.data());

		const auto seed = cmd.GetUInt64("seed");
		ASSERT_TRUE(seed.has_value());
		EXPECT_EQ(*seed, 0ull);
		EXPECT_FALSE(cmd.HasFlag("deterministic"));
		EXPECT_TRUE(cmd.GetUnknownArguments().empty());
	}
}

TEST(CommandLineTest, RejectsInvalidSeedValues)
{
	for (const char* bad : {"-1", "+42", " 42", "abc", "12abc", "18446744073709551616"})
	{
		FakeArgv	args{"--seed", bad};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetUInt64("seed").has_value()) << "Expected rejection for --seed " << bad;
	}

	{
		FakeArgv	args{"--seed"};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetUInt64("seed").has_value());
	}
	{
		FakeArgv	args{"--seed="};
		CommandLine cmd(args.argc(), args.data());
		EXPECT_FALSE(cmd.GetUInt64("seed").has_value());
	}
	{
		FakeArgv	args{"--seed", "1", "--seed", "2"};
		CommandLine cmd(args.argc(), args.data());
		ASSERT_TRUE(cmd.GetUInt64("seed").has_value());
		EXPECT_EQ(*cmd.GetUInt64("seed"), 2ull);
	}
}

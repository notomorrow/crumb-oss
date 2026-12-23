// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Core/Args/Arg.hpp>

#include <Shared/TestApplet.hpp>

using namespace CR;

namespace {


struct ScopedArgReset
{
	ScopedArgReset()
	{
		ResetArgs();
	}

	~ScopedArgReset()
	{
		ResetArgs();
	}
};

} // namespace

TEST_CASE("An applet in its own file is found by its name, ignoring case and without its suffix")
{
	const AppletInfo* found = FindApplet("TestApplet");
	REQUIRE(found != nullptr);
	CHECK(found->Name == "TestApplet");
	CHECK(FindApplet("testapplet") == found);
	CHECK(FindApplet("Test") == found);
	CHECK(FindApplet("Applet") == nullptr);
	CHECK(FindApplet("NoSuchApplet") == nullptr);
}

TEST_CASE("The runner gives an applet its arguments and returns its result as the exit code")
{
	ScopedArgReset reset;
	const int32 runs = gTestAppletRuns;

	const char* run_argv[] = {"crumb", "Test", "-Greeting", "hi there"};
	CHECK(RunApplet({}, 4, run_argv) == 0);
	CHECK(gTestAppletRuns == runs + 1);
	CHECK(gTestAppletLastGreeting == "hi there");

	ResetArgs();
	const char* fail_argv[] = {"crumb", "TestApplet", "-TestApplet.Fail=2"};
	CHECK(RunApplet({}, 3, fail_argv) == 1);
	CHECK(gTestAppletRuns == runs + 2);
}

TEST_CASE("The runner refuses bad arguments and unknown applets without running anything")
{
	ScopedArgReset reset;
	const int32 runs = gTestAppletRuns;

	const char* bad_argv[] = {"crumb", "TestApplet", "-Nope=1"};
	CHECK(RunApplet({}, 3, bad_argv) == 1);

	const char* missing_argv[] = {"crumb", "NoSuchApplet"};
	CHECK(RunApplet({}, 2, missing_argv) == 1);

	const char* help_argv[] = {"crumb", "TestApplet", "-help"};
	CHECK(RunApplet({}, 3, help_argv) == 0);

	CHECK(gTestAppletRuns == runs);
}

TEST_CASE("The editor finds the applet an -applet flag names")
{
	const char* argv[] = {"crumb", "-Port", "5", "-applet", "TestApplet", "-Greeting", "x"};
	CHECK(FindAppletFlag(7, argv) == 4);

	const char* no_flag[] = {"crumb", "-applet"};
	CHECK(FindAppletFlag(2, no_flag) == 0);
}

TEST_CASE("The editor keeps the arguments given before -applet")
{
	const char* argv[] = {"crumb", "-Port", "5", "-applet", "TestApplet", "-Greeting", "x"};
	const Array<const char*> applet_argv = MakeAppletArgv(7, argv, 4);

	REQUIRE(applet_argv.Size() == 6);
	CHECK(StringView(applet_argv[0]) == "-applet");
	CHECK(StringView(applet_argv[1]) == "TestApplet");
	CHECK(StringView(applet_argv[2]) == "-Port");
	CHECK(StringView(applet_argv[3]) == "5");
	CHECK(StringView(applet_argv[4]) == "-Greeting");
	CHECK(StringView(applet_argv[5]) == "x");
}

TEST_CASE("Preparing an applet merges its arguments without running it")
{
	ScopedArgReset reset;
	const int32 runs = gTestAppletRuns;
	const char* argv[] = {"crumb", "TestApplet", "-Greeting=prepared"};

	const AppletLaunch launch = PrepareApplet({}, 3, argv);
	REQUIRE(launch.pApplet != nullptr);
	CHECK(gTestAppletRuns == runs);
	CHECK(RunPreparedApplet(*launch.pApplet) == 0);
	CHECK(gTestAppletLastGreeting == "prepared");
}

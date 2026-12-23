// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>

#include <Shared/TempPath.hpp>

using namespace CR;

namespace {

Arg<uint32> gArgArgTestPort("ArgTest.Port", 7, "A port the argument tests read");
Arg<bool> gArgArgTestVerbose("ArgTest.Verbose", false, "A flag the argument tests read");
Arg<String> gArgArgTestName("ArgTest.Name", "none", "A name the argument tests read");
Arg<float32> gArgArgTestScale("ArgTest.Scale", 1.0f, "A scale the argument tests read");
Arg<String> gArgArgTestShadowWhole("ArgTestShadow", "whole", "An argument whose whole name is another's short name");
Arg<String> gArgArgTestShadowShort("ArgTest.ArgTestShadow", "short", "An applet argument sharing that short name");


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

Array<String> MakeArgs(std::initializer_list<const char*> words)
{
	Array<String> args;

	for (const char* word : words)
	{
		args.PushBack(StringView(word));
	}

	return args;
}

Result<void> ApplyWords(std::initializer_list<const char*> words, StringView applet_name = {})
{
	const Array<String> args = MakeArgs(words);
	Array<String> positional;
	const Array<ArgAssignment> assignments =
		ParseArgAssignments(Span<const String>(args.Data(), args.Size()), applet_name, positional);

	return ApplyArgLayer(Span<const ArgAssignment>(assignments.Data(), assignments.Size()), applet_name);
}

} // namespace

TEST_CASE("Arguments read -Name value, -Name=value and a bool's name alone, ignoring case")
{
	ScopedArgReset reset;

	CHECK(gArgArgTestPort.Get() == 7);
	CHECK_FALSE(gArgArgTestPort.IsSet());

	REQUIRE(ApplyWords({"-ArgTest.Port", "8080", "-argtest.name=Box", "-ArgTest.Verbose", "-ArgTest.Scale=0.5"}));
	CHECK(gArgArgTestPort.Get() == 8080);
	CHECK(gArgArgTestPort.IsSet());
	CHECK(gArgArgTestName.Get() == "Box");
	CHECK(gArgArgTestVerbose.Get());
	CHECK(gArgArgTestScale.Get() == 0.5f);
}

TEST_CASE("A bool given alone doesn't take the next word, which stays positional")
{
	ScopedArgReset reset;
	const Array<String> args = MakeArgs({"input.txt", "-ArgTest.Verbose", "output.txt", "-ArgTest.Port", "9"});
	Array<String> positional;
	const Array<ArgAssignment> assignments =
		ParseArgAssignments(Span<const String>(args.Data(), args.Size()), {}, positional);

	REQUIRE(ApplyArgLayer(Span<const ArgAssignment>(assignments.Data(), assignments.Size())));
	REQUIRE(positional.Size() == 2);
	CHECK(positional[0] == "input.txt");
	CHECK(positional[1] == "output.txt");
	CHECK(gArgArgTestVerbose.Get());
	CHECK(gArgArgTestPort.Get() == 9);
}

TEST_CASE("Later layers win, and a config file's Args object is a layer")
{
	ScopedArgReset reset;
	TempPath folder("ArgTestConfig", true);
	const String config = Format("{}/Settings.cdf", folder.Path());
	REQUIRE(WriteTextFileAtomically(
		config.View(),
		"Settings { Args = { ArgTest = { Port = 100, Name = \"FromConfig\", Verbose = true } } }"));

	const String config_files[] = {config};
	const char* argv[] = {"Tool", "-ArgTest.Port=200"};
	REQUIRE(MergeArgs(config_files, 2, argv));

	CHECK(gArgArgTestPort.Get() == 200);
	CHECK(gArgArgTestName.Get() == "FromConfig");
	CHECK(gArgArgTestVerbose.Get());
}

TEST_CASE("An applet's arguments may be given without its name")
{
	ScopedArgReset reset;

	REQUIRE(ApplyWords({"-Port", "11", "-Name=Short"}, "ArgTest"));
	CHECK(gArgArgTestPort.Get() == 11);
	CHECK(gArgArgTestName.Get() == "Short");
	CHECK_FALSE(ApplyWords({"-Port", "11"}));
}

TEST_CASE("An applet's arguments are found under its command name too, and win over another's whole name")
{
	ScopedArgReset reset;

	REQUIRE(ApplyWords({"-Port", "12", "-Verbose"}, "ArgTestApplet"));
	CHECK(gArgArgTestPort.Get() == 12);
	CHECK(gArgArgTestVerbose.Get());

	REQUIRE(ApplyWords({"-ArgTestShadow", "applet"}, "ArgTest"));
	CHECK(gArgArgTestShadowShort.Get() == "applet");
	CHECK_FALSE(gArgArgTestShadowWhole.IsSet());

	REQUIRE(ApplyWords({"-ArgTestShadow", "global"}));
	CHECK(gArgArgTestShadowWhole.Get() == "global");

	REQUIRE(ApplyWords({"-ArgTestShadow", "other"}, "UnrelatedApplet"));
	CHECK(gArgArgTestShadowWhole.Get() == "other");
}

TEST_CASE("An unknown name or a bad value fails, naming it and listing the arguments")
{
	ScopedArgReset reset;

	const Result<void> unknown = ApplyWords({"-NoSuchArgument", "1"});
	REQUIRE_FALSE(unknown);
	CHECK(unknown.error().Message().Contains("Unknown argument -NoSuchArgument"));
	CHECK(unknown.error().Message().Contains("-ArgTest.Port (default 7) : A port the argument tests read"));

	const Result<void> bad = ApplyWords({"-ArgTest.Port", "many"});
	REQUIRE_FALSE(bad);
	CHECK(bad.error().Message().Contains("'many' is not a valid value for argument -ArgTest.Port"));
	CHECK(gArgArgTestPort.Get() == 7);

	CHECK_FALSE(ApplyWords({"-ArgTest.Name"}));
}

TEST_CASE("A negative number after a name is its value, not another name")
{
	ScopedArgReset reset;

	REQUIRE(ApplyWords({"-ArgTest.Scale", "-0.5"}));
	CHECK(gArgArgTestScale.Get() == -0.5f);

	REQUIRE(ApplyWords({"-ArgTest.Scale", "-.25"}));
	CHECK(gArgArgTestScale.Get() == -0.25f);
	CHECK_FALSE(ApplyWords({"-ArgTest.Port", "-ArgTest.Verbose"}));
}

TEST_CASE("Merging again replaces the positional words")
{
	ScopedArgReset reset;
	const char* first[] = {"Tool", "one", "two"};
	const char* second[] = {"Tool", "three"};

	REQUIRE(MergeArgs({}, 3, first));
	CHECK(GetPositionalArgs().Size() == 2);

	REQUIRE(MergeArgs({}, 2, second));
	REQUIRE(GetPositionalArgs().Size() == 1);
	CHECK(GetPositionalArgs()[0] == "three");
}

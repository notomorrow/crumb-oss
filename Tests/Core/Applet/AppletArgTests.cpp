// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Core/Args/Arg.hpp>
#include <Core/Threads/TaskSystem.hpp>

namespace CR {


class ClassNamedArgsApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(ClassNamedArgsApplet)


class CommandNamedArgsApplet final : public Applet
{
public:
	Result<void> Run() override;
};

CR_DECLARE_APPLET(CommandNamedArgsApplet)

namespace {

Arg<String> gArgClassNamedRoot("ClassNamedArgsApplet.Root", "class-root", "The class-named applet's root");
Arg<bool> gArgClassNamedForce("ClassNamedArgsApplet.Force", false, "The class-named applet's flag");
Arg<String> gArgCommandNamedRoot("CommandNamedArgs.Root", "command-root", "The command-named applet's root");
Arg<String> gArgCommandNamedServer("CommandNamedArgs.Server", "", "The command-named applet's server");

String gClassNamedSeenRoot;
String gCommandNamedSeenRoot;
TaskSystem* gCommandNamedSeenTasks = nullptr;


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

Result<void> ClassNamedArgsApplet::Run()
{
	gClassNamedSeenRoot = gArgClassNamedRoot.Get();

	return {};
}

Result<void> CommandNamedArgsApplet::Run()
{
	gCommandNamedSeenRoot = gArgCommandNamedRoot.Get();
	gCommandNamedSeenTasks = GetTaskSystem();

	return {};
}

CR_DEFINE_APPLET(ClassNamedArgsApplet)

CR_DEFINE_APPLET(CommandNamedArgsApplet)

} // namespace CR

using namespace CR;

TEST_CASE("An applet's command name is its class name without a trailing Applet")
{
	CHECK(GetAppletCommandName("SubmitApplet") == "Submit");
	CHECK(GetAppletCommandName("submitapplet") == "submit");
	CHECK(GetAppletCommandName("Submit") == "Submit");
	CHECK(GetAppletCommandName("Applet") == "Applet");
	CHECK(GetAppletCommandName("") == "");
}

TEST_CASE("Arguments declared under the command name or the class name are both given by their short name")
{
	ScopedArgReset reset;

	const char* command_argv[] = {"crumb", "CommandNamedArgs", "-Root", "/from/command", "-Server=host:1"};
	CHECK(RunApplet({}, 5, command_argv) == 0);
	CHECK(gCommandNamedSeenRoot == "/from/command");
	CHECK(gArgCommandNamedServer.Get() == "host:1");

	ResetArgs();
	const char* class_argv[] = {"crumb", "classnamedargs", "-root", "/from/class", "-Force"};
	CHECK(RunApplet({}, 5, class_argv) == 0);
	CHECK(gClassNamedSeenRoot == "/from/class");
	CHECK(gArgClassNamedForce.Get());
}

TEST_CASE("Two applets each with an argument of the same short name don't touch each other's")
{
	ScopedArgReset reset;

	const char* class_argv[] = {"crumb", "ClassNamedArgs", "-Root", "one"};
	REQUIRE(PrepareApplet({}, 4, class_argv).pApplet != nullptr);
	CHECK(gArgClassNamedRoot.Get() == "one");
	CHECK_FALSE(gArgCommandNamedRoot.IsSet());
	CHECK(gArgCommandNamedRoot.Get() == "command-root");

	ResetArgs();
	const char* command_argv[] = {"crumb", "CommandNamedArgs", "-Root", "two"};
	REQUIRE(PrepareApplet({}, 4, command_argv).pApplet != nullptr);
	CHECK(gArgCommandNamedRoot.Get() == "two");
	CHECK_FALSE(gArgClassNamedRoot.IsSet());

	ResetArgs();
	const char* other_argv[] = {"crumb", "CommandNamedArgs", "-Force"};
	CHECK(PrepareApplet({}, 3, other_argv).pApplet == nullptr);
	CHECK_FALSE(gArgClassNamedForce.IsSet());
}

TEST_CASE("An applet's argument may also be given with either prefix")
{
	ScopedArgReset reset;

	const char* command_prefix[] = {"crumb", "CommandNamedArgs", "-CommandNamedArgs.Root=a"};
	REQUIRE(PrepareApplet({}, 3, command_prefix).pApplet != nullptr);
	CHECK(gArgCommandNamedRoot.Get() == "a");

	ResetArgs();
	const char* class_prefix[] = {"crumb", "CommandNamedArgs", "-CommandNamedArgsApplet.Root=b"};
	REQUIRE(PrepareApplet({}, 3, class_prefix).pApplet != nullptr);
	CHECK(gArgCommandNamedRoot.Get() == "b");

	ResetArgs();
	const char* command_on_class[] = {"crumb", "ClassNamedArgs", "-ClassNamedArgs.Root=c"};
	REQUIRE(PrepareApplet({}, 3, command_on_class).pApplet != nullptr);
	CHECK(gArgClassNamedRoot.Get() == "c");
}

TEST_CASE("Help and errors list an applet's arguments as the command line takes them")
{
	ScopedArgReset reset;

	String text;
	DescribeAppletArgs("CommandNamedArgsApplet", text);
	CHECK(text.Contains("  -Root (default command-root) : The command-named applet's root\n"));
	CHECK(text.Contains("  -Server (default ) :"));
	CHECK_FALSE(text.Contains("CommandNamedArgs."));
	CHECK_FALSE(text.Contains("class-root"));

	String class_text;
	DescribeAppletArgs("ClassNamedArgsApplet", class_text);
	CHECK(class_text.Contains("  -Root (default class-root) :"));
	CHECK(class_text.Contains("  -Force (default false) :"));
	CHECK_FALSE(class_text.Contains("ClassNamedArgsApplet."));

	const char* help_argv[] = {"crumb", "CommandNamedArgs", "-help"};
	const AppletLaunch help = PrepareApplet({}, 3, help_argv);
	CHECK(help.pApplet == nullptr);
	CHECK(help.ExitCode == 0);

	ArgAssignment unknown;
	unknown.Name = "Nope";
	unknown.Value = "1";
	unknown.bHasValue = true;
	const Result<void> failed = ApplyArgLayer(Span<const ArgAssignment>(&unknown, 1), "CommandNamedArgsApplet");
	REQUIRE_FALSE(failed);
	CHECK(failed.error().Message().Contains("Unknown argument -Nope"));
	CHECK(failed.error().Message().Contains("CommandNamedArgs takes these arguments:"));
	CHECK(failed.error().Message().Contains("  -Root (default command-root)"));
}

TEST_CASE("A prepared applet reaches the task system the launcher hands it")
{
	ScopedArgReset reset;
	const char* argv[] = {"crumb", "CommandNamedArgs"};
	const AppletLaunch launch = PrepareApplet({}, 2, argv);
	REQUIRE(launch.pApplet != nullptr);

	TaskSystemDesc desc;
	desc.NumForegroundWorkers = 1;
	desc.NumBackgroundWorkers = 1;
	desc.NumPriorityWorkers = 1;
	TaskSystem tasks(std::move(desc));

	CHECK(RunPreparedApplet(*launch.pApplet, &tasks) == 0);
	CHECK(gCommandNamedSeenTasks == &tasks);

	CHECK(RunPreparedApplet(*launch.pApplet) == 0);
	CHECK(gCommandNamedSeenTasks == nullptr);

	tasks.Stop();
}

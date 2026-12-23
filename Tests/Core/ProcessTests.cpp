// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Shared/Environment.hpp>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#if CR_PLATFORM_WINDOWS
#	include <Core/IO/WidePath.hpp>
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <Windows.h>
#	include <shellapi.h>
#elif CR_PLATFORM_MACOS
#	include <crt_externs.h>
#	include <unistd.h>
#else
#	include <unistd.h>
#endif

namespace CR {

namespace {

constexpr const char* kProcessTestModeVar = "CR_PROCESS_TEST_MODE";

void SetEnvVar(const char* name, const char* value)
{
#if CR_PLATFORM_WINDOWS
	_putenv_s(name, value);
#else
	if (value[0] == '\0')
	{
		unsetenv(name);
	}
	else
	{
		setenv(name, value, 1);
	}
#endif
}

/// Returns this process's own arguments. Linux reads them to the end of the file, since /proc gives every size as zero.
Array<String> GetOwnArguments()
{
	Array<String> args;

#if CR_PLATFORM_WINDOWS
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

	if (argv != nullptr)
	{
		for (int index = 0; index < argc; ++index)
		{
			const size_t length = wcslen(argv[index]);
			const Result<String> utf8 = WideToUtf8(Span<const wchar_t>(argv[index], length));

			if (utf8)
			{
				args.PushBack(*utf8);
			}
		}

		LocalFree(argv);
	}
#elif CR_PLATFORM_MACOS
	const int argc = *_NSGetArgc();
	char** argv = *_NSGetArgv();

	for (int index = 0; index < argc; ++index)
	{
		args.PushBack(String(argv[index]));
	}
#else
	std::FILE* file = std::fopen("/proc/self/cmdline", "rb");

	if (file != nullptr)
	{
		String arg;

		for (int character = std::fgetc(file); character != EOF; character = std::fgetc(file))
		{
			if (character == '\0')
			{
				args.PushBack(arg);
				arg.Clear();
			}
			else
			{
				arg.PushBack(static_cast<char>(character));
			}
		}

		std::fclose(file);
	}
#endif

	return args;
}

Result<ChildProcess> StartSelfMode(const char* mode, Span<const String> extra_args = {})
{
	CR_TRY_ASSIGN(const String exe, GetExecutablePath());
	Array<String> args;
	args.PushBack("--test-case=Process child helper");
	args.PushBack("--no-intro");

	for (const String& arg : extra_args)
	{
		args.PushBack(arg);
	}

	SetEnvVar(kProcessTestModeVar, mode);
	Result<ChildProcess> started = ChildProcess::Start(exe.View(), Span<const String>(args.Data(), args.Size()));
	SetEnvVar(kProcessTestModeVar, "");

	return started;
}

} // namespace

TEST_CASE("Process child helper")
{
	const std::string mode = GetEnvironmentValue(kProcessTestModeVar);

	if (mode.empty())
	{
		return;
	}

	if (mode == "lines")
	{
		std::fputs("line one\n", stdout);
		std::fflush(stdout);
		std::fputs("line two stderr\n", stderr);
		std::fflush(stderr);
		std::fputs("line three", stdout);
		std::fflush(stdout);
		std::_Exit(42);
	}

	if (mode == "echo_args")
	{
		const Array<String> args = GetOwnArguments();

		for (size_t index = 0; index < args.Size(); ++index)
		{
			if (args[index].View() == "ARG_MARKER")
			{
				for (size_t next = index + 1; next < args.Size(); ++next)
				{
					std::fprintf(stdout, "ARG:%s\n", args[next].CStr());
				}

				break;
			}
		}

		std::fflush(stdout);
		std::_Exit(0);
	}

	if (mode == "sleep")
	{
		std::fputs("sleeping\n", stdout);
		std::fflush(stdout);
		std::this_thread::sleep_for(std::chrono::seconds(30));
		std::_Exit(0);
	}

	if (mode == "spawn_grandchild")
	{
		const Result<ChildProcess> grandchild = StartSelfMode("sleep");

		if (!grandchild)
		{
			std::_Exit(2);
		}

		std::fputs("grandchild_ready\n", stdout);
		std::fflush(stdout);
		std::this_thread::sleep_for(std::chrono::seconds(30));
		std::_Exit(0);
	}

	if (mode == "touch_file")
	{
		const Array<String> args = GetOwnArguments();

		for (size_t index = 0; index + 1 < args.Size(); ++index)
		{
			if (args[index].View() == "TOUCH_PATH")
			{
				(void)WriteTextFileAtomically(args[index + 1].View(), "ok");

				break;
			}
		}

		std::_Exit(0);
	}
}

TEST_CASE("Core.Process executable path")
{
	const Result<String> path = GetExecutablePath();
	REQUIRE(path.has_value());
	CHECK(!path->IsEmpty());
	CHECK(FileExists(path->View()));

	const Result<String> folder = GetExecutableFolder();
	REQUIRE(folder.has_value());
	CHECK(FolderExists(folder->View()));
}

TEST_CASE("Core.Process missing program fails to start")
{
	const Result<ChildProcess> child = ChildProcess::Start("this_program_does_not_exist_crumb_12345");
	CHECK(!child.has_value());

	const Result<> launched = LaunchProcess("this_program_does_not_exist_crumb_12345");
	CHECK(!launched.has_value());
}

#if CR_PLATFORM_WINDOWS

TEST_CASE("Core.Process cmd.exe named by a path with slashes reads only the switches given to it")
{
	const String args[] = {String("/c"), String("exit 7")};
	Result<ChildProcess> child = ChildProcess::Start("C:/Windows/System32/cmd.exe", Span<const String>(args, 2), StringView());
	REQUIRE(child);

	const Result<int32> exit_code = child->Wait();
	REQUIRE(exit_code);
	CHECK(*exit_code == 7);
}

#endif

TEST_CASE("Core.Process reads merged stdout and stderr lines and returns exit code")
{
	Result<ChildProcess> started = StartSelfMode("lines");
	REQUIRE(started.has_value());

	Array<String> lines;
	String line;

	while (started->ReadLine(line))
	{
		lines.PushBack(line);
	}

	const Result<int32> code = started->Wait();
	REQUIRE(code.has_value());
	CHECK(*code == 42);
	REQUIRE(lines.Size() == 3);
	CHECK(lines[0] == "line one");
	CHECK(lines[1] == "line two stderr");
	CHECK(lines[2] == "line three");
}

TEST_CASE("Core.Process preserves arguments with spaces quotes and trailing backslashes")
{
	const String args[] = {
		"ARG_MARKER",
		"plain",
		"two words",
		"with \"quotes\" inside",
		"trailing\\backslash\\",
		"mixed \\\"escaped\\\\",
		"",
	};

	Result<ChildProcess> started = StartSelfMode("echo_args", Span<const String>(args, 7));
	REQUIRE(started.has_value());

	Array<String> echoed;
	String line;

	while (started->ReadLine(line))
	{
		if (line.View().StartsWith("ARG:"))
		{
			echoed.PushBack(line.View().Substring(4));
		}
	}

	const Result<int32> code = started->Wait();
	REQUIRE(code.has_value());
	CHECK(*code == 0);
	REQUIRE(echoed.Size() == 6);
	CHECK(echoed[0] == "plain");
	CHECK(echoed[1] == "two words");
	CHECK(echoed[2] == "with \"quotes\" inside");
	CHECK(echoed[3] == "trailing\\backslash\\");
	CHECK(echoed[4] == "mixed \\\"escaped\\\\");
	CHECK(echoed[5] == "");
}

TEST_CASE("Core.Process kill ends child and grandchild tree")
{
	Result<ChildProcess> started = StartSelfMode("spawn_grandchild");
	REQUIRE(started.has_value());

	String line;
	REQUIRE(started->ReadLine(line));
	CHECK(line == "grandchild_ready");

	const auto start_time = std::chrono::steady_clock::now();
	started->Kill();

	while (started->ReadLine(line))
	{
	}

	(void)started->Wait();
	const auto elapsed = std::chrono::steady_clock::now() - start_time;
	CHECK(elapsed < std::chrono::seconds(5));
}

TEST_CASE("Core.Process killing a child that already ended returns at once")
{
	Result<ChildProcess> started = StartSelfMode("lines");
	REQUIRE(started.has_value());

	String line;

	while (started->ReadLine(line))
	{
	}

	std::this_thread::sleep_for(std::chrono::milliseconds(50));

	const auto start_time = std::chrono::steady_clock::now();
	started->Kill();
	const auto elapsed = std::chrono::steady_clock::now() - start_time;
	CHECK(elapsed < std::chrono::milliseconds(100));

	(void)started->Wait();
}

TEST_CASE("Core.Process destroying running child terminates it")
{
	const auto start_time = std::chrono::steady_clock::now();

	{
		Result<ChildProcess> started = StartSelfMode("sleep");
		REQUIRE(started.has_value());

		String line;
		REQUIRE(started->ReadLine(line));
		CHECK(line == "sleeping");
	}

	const auto elapsed = std::chrono::steady_clock::now() - start_time;
	CHECK(elapsed < std::chrono::seconds(5));
}

TEST_CASE("Core.Process LaunchProcess starts detached process")
{
	const Result<String> exe = GetExecutablePath();
	REQUIRE(exe.has_value());

	const String marker_path = JoinPath(FolderOf(exe->View()), "process_launch_test_marker.txt");
	(void)RemoveFile(marker_path.View());

	const String args[] = {
		"--test-case=Process child helper",
		"TOUCH_PATH",
		marker_path,
	};

	SetEnvVar(kProcessTestModeVar, "touch_file");
	const Result<> launched = LaunchProcess(exe->View(), Span<const String>(args, 3));
	SetEnvVar(kProcessTestModeVar, "");
	REQUIRE(launched.has_value());

	bool created = false;

	for (int attempt = 0; attempt < 50; ++attempt)
	{
		if (FileExists(marker_path.View()))
		{
			created = true;

			break;
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}

	CHECK(created);
	(void)RemoveFile(marker_path.View());
}

} // namespace CR

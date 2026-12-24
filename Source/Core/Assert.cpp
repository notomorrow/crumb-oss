// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Assert.hpp>

#include <Core/IO/File.hpp>
#include <Core/Logging/Logger.hpp>

#include <atomic>
#include <cstdio>
#include <cstdlib>

#if CR_PLATFORM_WINDOWS
#	include <Windows.h>
#elif CR_PLATFORM_MACOS
#	include <sys/sysctl.h>
#	include <sys/types.h>
#	include <unistd.h>
#elif CR_PLATFORM_LINUX
#	include <cstring>
#endif

namespace {

std::atomic<CR::AssertHandler> gAssertHandler = nullptr;

void BreakIntoDebugger()
{
#if defined(_MSC_VER)
	__debugbreak();
#elif defined(__clang__)
	__builtin_debugtrap();
#else
	__builtin_trap();
#endif
}

} // namespace

namespace CR {

void SetAssertHandler(AssertHandler handler)
{
	gAssertHandler.store(handler, std::memory_order_release);
}

bool IsDebuggerAttached()
{
#if CR_PLATFORM_WINDOWS
	return ::IsDebuggerPresent() != 0;
#elif CR_PLATFORM_MACOS
	int query[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
	kinfo_proc info = {};
	size_t size = sizeof(info);

	if (sysctl(query, 4, &info, &size, nullptr, 0) != 0)
	{
		return false;
	}

	return (info.kp_proc.p_flag & P_TRACED) != 0;
#elif CR_PLATFORM_LINUX
	CR::File status;

	if (!status.Open("/proc/self/status", CR::File::EModType::Read, CR::File::EDataType::Text))
	{
		return false;
	}

	char line[256];
	bool traced = false;

	CR::StringView text;

	while (status.ReadLine(CR::Span<char>(line, sizeof(line)), text).value_or(false))
	{
		if (text.Size() >= 10 && std::strncmp(text.Data(), "TracerPid:", 10) == 0)
		{
			traced = std::atoi(text.Data() + 10) != 0;
			break;
		}
	}

	return traced;
#else
	return false;
#endif
}

void ReportAssertFailure(const char* expression, const char* file, int line, const char* message)
{
	std::fprintf(stderr, "%s(%d): assertion failed: %s\n", file, line, expression);

	if (message[0] != '\0')
	{
		std::fprintf(stderr, "    %s\n", message);
	}

	std::fflush(stderr);

	const AssertHandler handler = gAssertHandler.load(std::memory_order_acquire);

	if (handler != nullptr)
	{
		handler(AssertFailure{expression, message, file, line});
	}

	if (IsDebuggerAttached())
	{
		BreakIntoDebugger();
	}
}

void AssertFailed(const char* expression, const char* file, int line, const char* message)
{
	ReportAssertFailure(expression, file, line, message);
	Logger::GetInstance().Flush();
	std::abort();
}

} // namespace CR

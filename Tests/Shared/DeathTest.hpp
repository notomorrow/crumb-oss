// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Shared/Environment.hpp>

#include <Core/Assert.hpp>
#include <Core/Types.hpp>

#include <doctest/doctest.h>

#include <csignal>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>
#include <unordered_map>

#if defined(_WIN32)
#	include <stdlib.h>
#else
#	include <sys/wait.h>
#endif

namespace CR {


inline constexpr const char* kDeathTestVariable = "CR_DEATH_TEST_CALL";


inline constexpr int kDeathTestMatchedExitCode = 86;


inline const char* gDeathTestExpected = "";

inline void SetDeathTestVariable(const char* value)
{
#if defined(_WIN32)
	_putenv_s(kDeathTestVariable, value);
#else
	setenv(kDeathTestVariable, value, 1);
#endif
}


inline std::string GetDeathTestVariable()
{
	return GetEnvironmentValue(kDeathTestVariable);
}

inline void ClearDeathTestVariable()
{
#if defined(_WIN32)
	_putenv_s(kDeathTestVariable, "");
#else
	unsetenv(kDeathTestVariable);
#endif
}


inline bool ExitedWithCode(int status, int code)
{
#if defined(_WIN32)
	return status == code;
#else
	return status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == code;
#endif
}


inline std::string DeathTestCommand(const char* binary, const char* test_case)
{
#if defined(_WIN32)
	return std::string("\"\"") + binary + "\" --test-case=\"" + test_case + "\" >nul 2>&1\"";
#else
	return std::string("\"") + binary + "\" --test-case=\"" + test_case + "\" >/dev/null 2>&1";
#endif
}



inline uint32 NextDeathTestCall(uint32 line)
{
	static const void* sTestCase = nullptr;
	static std::unordered_map<uint32, uint32> sCalls;

	const void* test_case = doctest::getContextOptions()->currentTest;

	if (test_case != sTestCase)
	{
		sTestCase = test_case;
		sCalls.clear();
	}

	return sCalls[line]++;
}



inline void HandleDeathTestAssert(const AssertFailure& failure)
{
	if (std::strstr(failure.Message, gDeathTestExpected) != nullptr ||
	    std::strstr(failure.Expression, gDeathTestExpected) != nullptr)
	{
		std::_Exit(kDeathTestMatchedExitCode);
	}
}




template <typename Body>
bool Asserts(const char* expected, Body&& body, std::source_location where = std::source_location::current())
{
	if (expected == nullptr || expected[0] == '\0')
	{
		return false;
	}

	const std::string call = std::to_string(where.line()) + ":" + std::to_string(NextDeathTestCall(where.line()));
	const std::string running = GetDeathTestVariable();

	if (!running.empty())
	{
		if (call != running)
		{
			return true;
		}

#if defined(_WIN32)
		_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
		std::signal(SIGABRT, SIG_DFL);
		gDeathTestExpected = expected;
		SetAssertHandler(HandleDeathTestAssert);
		body();
		std::_Exit(0);
	}

	const doctest::ContextOptions* options = doctest::getContextOptions();
	const std::string command = DeathTestCommand(options->binary_name.c_str(), options->currentTest->m_name);

	SetDeathTestVariable(call.c_str());
	const int status = std::system(command.c_str());
	ClearDeathTestVariable();

	return ExitedWithCode(status, kDeathTestMatchedExitCode);
}

} // namespace CR

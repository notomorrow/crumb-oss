// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Shared/DeathTest.hpp>

#include <doctest/doctest.h>

#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32)
#	include <stdlib.h>
#endif

namespace CR {


inline constexpr const char* kExitTestCall = "exit";


inline constexpr const char* kExitTestUnsafeNameCharacters = ",\\\"$`%";


inline bool CanRerunTestCase(const char* name)
{
	return std::strpbrk(name, kExitTestUnsafeNameCharacters) == nullptr;
}



template <typename Body>
bool ExitsCleanly(Body&& body)
{
	if (GetDeathTestVariable() == kExitTestCall)
	{
		body();

#if defined(_WIN32)
		std::atexit([] { _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); });
#endif

		return true;
	}

	const doctest::ContextOptions* options = doctest::getContextOptions();
	const char* test_case = options->currentTest->m_name;

	if (!CanRerunTestCase(test_case))
	{
		MESSAGE("ExitsCleanly can't rerun a test case whose name holds any of " << std::string(kExitTestUnsafeNameCharacters));

		return false;
	}

	const std::string command = DeathTestCommand(options->binary_name.c_str(), test_case);

	SetDeathTestVariable(kExitTestCall);
	const int status = std::system(command.c_str());
	ClearDeathTestVariable();

	return ExitedWithCode(status, 0);
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Shared/DeathTest.hpp>

#include <cstdlib>
#include <string>

#if defined(_WIN32)
#	include <Windows.h>
#endif

namespace CR {


inline constexpr const char* kFaultTestCall = "fault";



template <typename Body>
bool Faults(Body&& body)
{
	if (GetDeathTestVariable() == kFaultTestCall)
	{
#if defined(_WIN32)
		SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
		_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
		body();
		std::_Exit(0);
	}

	const doctest::ContextOptions* options = doctest::getContextOptions();
	const std::string command = DeathTestCommand(options->binary_name.c_str(), options->currentTest->m_name);

	SetDeathTestVariable(kFaultTestCall);
	const int status = std::system(command.c_str());
	ClearDeathTestVariable();

	return status != 0 && status != -1;
}

} // namespace CR

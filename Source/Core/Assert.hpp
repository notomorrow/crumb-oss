// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

namespace CR {


struct AssertFailure
{
	const char* Expression = "";
	const char* Message = "";
	const char* File = "";
	int Line = 0;
};


using AssertHandler = void (*)(const AssertFailure& failure);


void SetAssertHandler(AssertHandler handler);


bool IsDebuggerAttached();



void ReportAssertFailure(const char* expression, const char* file, int line, const char* message = "");


[[noreturn]] void AssertFailed(const char* expression, const char* file, int line, const char* message = "");

} // namespace CR



#if CR_ASSERTS
#	define CR_ASSERT(expression, ...)                                                                                 \
		((expression)                                                                                                  \
		     ? (void)0                                                                                                 \
		     : ::CR::ReportAssertFailure(#expression, __FILE__, __LINE__ __VA_OPT__(, ) __VA_ARGS__))
#else
#	define CR_ASSERT(expression, ...) (void)sizeof(!(expression))
#endif

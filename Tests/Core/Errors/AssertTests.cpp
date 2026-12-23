// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Assert.hpp>
#include <Core/Format.hpp>
#include <Shared/DeathTest.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace {

using namespace CR;

int gSideEffects = 0;

[[maybe_unused]] int CountSideEffect()
{
	++gSideEffects;
	return gSideEffects;
}

#if CR_ASSERTS

std::atomic<bool> gHandlerCalled = false;
char gHandledMessage[256] = {};
char gHandledExpression[64] = {};
int gHandledLine = 0;

[[noreturn]] void ParkingHandler(const AssertFailure& failure)
{
	std::snprintf(gHandledMessage, sizeof(gHandledMessage), "%s", failure.Message);
	std::snprintf(gHandledExpression, sizeof(gHandledExpression), "%s", failure.Expression);
	gHandledLine = failure.Line;
	gHandlerCalled.store(true, std::memory_order_release);

	for (;;)
	{
		std::this_thread::sleep_for(std::chrono::hours(1));
	}
}

#endif

} // namespace

TEST_CASE("A passing assert doesn't evaluate its message arguments")
{
	gSideEffects = 0;

	CR_ASSERT(gSideEffects == 0);
	CR_ASSERT(gSideEffects == 0, "Literal message");
	CR_ASSERT(gSideEffects == 0, "Formatted message {}", CountSideEffect());

	CHECK(gSideEffects == 0);
}

#if CR_ASSERTS

TEST_CASE("A failed assert stops the program with or without a message")
{
	const int planes = 3;

	CHECK(Asserts("planes > 4", [&] { CR_ASSERT(planes > 4); }));
	CHECK(Asserts("Too few planes", [&] { CR_ASSERT(planes > 4, "Too few planes"); }));
	CHECK(Asserts("Brush has 3 planes", [&] { CR_ASSERT(planes > 4, "Brush has {} planes", planes); }));
	CHECK_FALSE(Asserts("Brush has", [&] { CR_ASSERT(planes < 4, "Brush has {} planes", planes); }));
}

TEST_CASE("A failed formatted assert reaches the handler with its message")
{
	SetAssertHandler(&ParkingHandler);

	const int planes = 3;
	const int line = __LINE__ + 1;
	std::thread([planes] { CR_ASSERT(planes > 4, "Brush has {} planes, needs {}", planes, 4); }).detach();

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);

	while (!gHandlerCalled.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	SetAssertHandler(nullptr);

	REQUIRE(gHandlerCalled.load(std::memory_order_acquire));
	CHECK(std::strcmp(gHandledMessage, "Brush has 3 planes, needs 4") == 0);
	CHECK(std::strcmp(gHandledExpression, "planes > 4") == 0);
	CHECK(gHandledLine == line);
}

#endif

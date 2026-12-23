// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Threads/CountingSemaphore.hpp>
#include <Shared/DeathTest.hpp>

#include <atomic>
#include <chrono>
#include <thread>

using namespace CR;

namespace {

constexpr uint32 kWaitLimitMs = 2000;

} // namespace

TEST_CASE("CountingSemaphore TryAcquire consumes up to the current count and Release restores it")
{
	CountingSemaphore semaphore(2);

	CHECK(semaphore.TryAcquire());
	CHECK(semaphore.TryAcquire());
	CHECK_FALSE(semaphore.TryAcquire());

	semaphore.Release();
	CHECK(semaphore.TryAcquire());
	CHECK_FALSE(semaphore.TryAcquire());
}

TEST_CASE("CountingSemaphore TryAcquireFor times out when no permit arrives")
{
	CountingSemaphore semaphore(0);

	const auto start = std::chrono::steady_clock::now();
	const bool acquired = semaphore.TryAcquireFor(20);
	const auto elapsed = std::chrono::steady_clock::now() - start;

	CHECK_FALSE(acquired);
	CHECK(elapsed >= std::chrono::milliseconds(19));
}

TEST_CASE("CountingSemaphore hands permits between two threads without losing wakeups")
{
	CountingSemaphore ping(0);
	CountingSemaphore pong(0);
	std::atomic<uint32> timeouts = 0;

	std::thread worker([&] {
		for (uint32 round = 0; round < 2000; ++round)
		{
			if (!ping.TryAcquireFor(kWaitLimitMs))
			{
				timeouts.fetch_add(1);

				return;
			}

			pong.Release();
		}
	});

	for (uint32 round = 0; round < 2000; ++round)
	{
		ping.Release();

		if (!pong.TryAcquireFor(kWaitLimitMs))
		{
			timeouts.fetch_add(1);
			break;
		}
	}

	worker.join();
	CHECK(timeouts.load() == 0);
}

#if CR_ASSERTS
TEST_CASE("CountingSemaphore asserts when Release exceeds its maximum count")
{
	CHECK(Asserts("exceeded its maximum", [] {
		CountingSemaphore semaphore(1, 1);
		semaphore.Release();
	}));
}
#endif

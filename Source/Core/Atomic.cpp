// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Atomic.hpp>

#include <algorithm>
#include <chrono>

#if CR_PLATFORM_WINDOWS
#	include <Windows.h>
#	pragma comment(lib, "Synchronization.lib")
#elif CR_PLATFORM_LINUX
#	include <cerrno>
#	include <climits>
#	include <ctime>
#	include <linux/futex.h>
#	include <sys/syscall.h>
#	include <unistd.h>
#elif CR_PLATFORM_MACOS
#	include <cerrno>
#	include <os/clock.h>
#	include <os/os_sync_wait_on_address.h>
#else
#	error "Atomic waits have no implementation for this platform"
#endif

namespace CR {

bool AtomicWaitFor(std::atomic<uint32>& value, uint32 expected, uint32 timeout_ms)
{
#if CR_PLATFORM_WINDOWS

	if (WaitOnAddress(&value, &expected, sizeof(uint32), timeout_ms))
	{
		return true;
	}

	return GetLastError() != ERROR_TIMEOUT;
#elif CR_PLATFORM_LINUX
	timespec timeout;
	timeout.tv_sec = static_cast<time_t>(timeout_ms / 1000);
	timeout.tv_nsec = static_cast<long>(timeout_ms % 1000) * 1000000;
	const long result = syscall(
		SYS_futex,
		reinterpret_cast<uint32*>(&value),
		FUTEX_WAIT_PRIVATE,
		expected,
		&timeout,
		nullptr,
		0);

	return result == 0 || errno != ETIMEDOUT;
#elif CR_PLATFORM_MACOS
	if (timeout_ms == 0)
	{
		return value.load(std::memory_order_acquire) != expected;
	}

	int result = 0;

	if (timeout_ms == kAtomicWaitForever)
	{
		result = os_sync_wait_on_address(&value, expected, sizeof(uint32), OS_SYNC_WAIT_ON_ADDRESS_NONE);
	}
	else
	{
		result = os_sync_wait_on_address_with_timeout(
			&value,
			expected,
			sizeof(uint32),
			OS_SYNC_WAIT_ON_ADDRESS_NONE,
			OS_CLOCK_MACH_ABSOLUTE_TIME,
			static_cast<uint64>(timeout_ms) * 1000000);
	}

	return result >= 0 || errno != ETIMEDOUT;
#endif
}

bool AtomicWaitUntil(std::atomic<uint32>& value, uint32 expected, uint32 timeout_ms, FunctionRef<bool()> done)
{
	if (timeout_ms == kAtomicWaitForever)
	{
		while (!done())
		{
			(void)AtomicWaitFor(value, expected, kAtomicWaitForever);
		}

		return true;
	}

	using Clock = std::chrono::steady_clock;

	const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);

	while (!done())
	{
		const Clock::time_point now = Clock::now();

		if (now >= deadline)
		{
			return false;
		}

		const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
		const uint32 wait_ms =
			static_cast<uint32>(std::min<uint64>(static_cast<uint64>(remaining) + 1, kAtomicWaitForever - 1));
		(void)AtomicWaitFor(value, expected, wait_ms);
	}

	return true;
}

void AtomicNotifyOne(std::atomic<uint32>& value)
{
#if CR_PLATFORM_WINDOWS
	WakeByAddressSingle(&value);
#elif CR_PLATFORM_LINUX
	syscall(SYS_futex, reinterpret_cast<uint32*>(&value), FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0);
#elif CR_PLATFORM_MACOS
	(void)os_sync_wake_by_address_any(&value, sizeof(uint32), OS_SYNC_WAKE_BY_ADDRESS_NONE);
#endif
}

void AtomicNotifyAll(std::atomic<uint32>& value)
{
#if CR_PLATFORM_WINDOWS
	WakeByAddressAll(&value);
#elif CR_PLATFORM_LINUX
	syscall(SYS_futex, reinterpret_cast<uint32*>(&value), FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
#elif CR_PLATFORM_MACOS
	(void)os_sync_wake_by_address_all(&value, sizeof(uint32), OS_SYNC_WAKE_BY_ADDRESS_NONE);
#endif
}

} // namespace CR

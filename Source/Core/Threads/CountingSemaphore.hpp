// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Types.hpp>

#include <atomic>

namespace CR {

class CountingSemaphore
{
public:
	static constexpr uint32 kMaxCount = 0x7fffffffu;

	explicit CountingSemaphore(uint32 initial_count, uint32 max_count = kMaxCount)
		: mCount(initial_count),
		  mMaxCount(max_count)
	{
		CR_ASSERT(max_count > 0 && max_count <= kMaxCount, "Invalid semaphore max count");
		CR_ASSERT(initial_count <= max_count, "Semaphore initial count exceeds its maximum");
	}

	CountingSemaphore(const CountingSemaphore&) = delete;
	CountingSemaphore& operator=(const CountingSemaphore&) = delete;

	void Release();

	bool TryAcquire();

	bool TryAcquireFor(uint32 timeout_ms);

private:
	std::atomic<uint32> mCount;
	uint32 mMaxCount = kMaxCount;
};

} // namespace CR

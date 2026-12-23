// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/CountingSemaphore.hpp>

#include <Core/Atomic.hpp>

namespace CR {

void CountingSemaphore::Release()
{
	const uint32 previous = mCount.fetch_add(1, std::memory_order_release);
	CR_ASSERT(previous < mMaxCount, "CountingSemaphore count exceeded its maximum");
	(void)previous;
	AtomicNotifyOne(mCount);
}

bool CountingSemaphore::TryAcquire()
{
	uint32 count = mCount.load(std::memory_order_relaxed);

	while (count > 0)
	{
		if (mCount.compare_exchange_weak(count, count - 1, std::memory_order_acquire, std::memory_order_relaxed))
		{
			return true;
		}
	}

	return false;
}

bool CountingSemaphore::TryAcquireFor(uint32 timeout_ms)
{
	return AtomicWaitUntil(mCount, 0, timeout_ms, [this] { return TryAcquire(); });
}

} // namespace CR

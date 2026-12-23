// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>
#include <Core/Threads/SpinBackoff.hpp>
#include <Core/Types.hpp>

#include <atomic>

namespace CR {

class SpinLock
{
public:
	SpinLock() = default;
	SpinLock(const SpinLock&) = delete;
	SpinLock& operator=(const SpinLock&) = delete;

	void LockWriter()
	{
		SpinBackoff spin;

		while (true)
		{
			uint32 state = mState.load(std::memory_order_relaxed);

			if ((state & ~kWriterWaiting) == 0)
			{
				if (mState.compare_exchange_weak(
						state,
						kWriterHeld,
						std::memory_order_acquire,
						std::memory_order_relaxed))
				{
					return;
				}

				continue;
			}

			if ((state & kWriterWaiting) == 0)
			{
				mState.fetch_or(kWriterWaiting, std::memory_order_relaxed);
			}

			spin.Wait();
		}
	}

	CR_FORCEINLINE bool TryLockWriter()
	{
		uint32 state = mState.load(std::memory_order_relaxed);

		return (state & ~kWriterWaiting) == 0 && mState.compare_exchange_strong(
													 state,
													 kWriterHeld,
													 std::memory_order_acquire,
													 std::memory_order_relaxed);
	}

	CR_FORCEINLINE void UnlockWriter()
	{
		mState.fetch_and(~kWriterHeld, std::memory_order_release);
	}

	void LockReader()
	{
		SpinBackoff spin;

		while (!TryLockReader())
		{
			spin.Wait();
		}
	}

	CR_FORCEINLINE bool TryLockReader()
	{
		uint32 state = mState.load(std::memory_order_relaxed);

		return (state & (kWriterHeld | kWriterWaiting)) == 0 && mState.compare_exchange_strong(
																	state,
																	state + kReader,
																	std::memory_order_acquire,
																	std::memory_order_relaxed);
	}

	CR_FORCEINLINE void UnlockReader()
	{
		mState.fetch_sub(kReader, std::memory_order_release);
	}

private:
	static constexpr uint32 kWriterHeld = 1;
	static constexpr uint32 kWriterWaiting = 2;
	static constexpr uint32 kReader = 4;

private:
	std::atomic<uint32> mState = 0;
};

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>

#include <shared_mutex>
#include <thread>
#include <type_traits>

namespace {

using namespace CR;

struct LockState
{
	bool bExclusiveFree = false;
	bool bSharedFree = false;
};

bool TryLockExclusive(SpinLock& lock)
{
	if (!lock.TryLockWriter())
	{
		return false;
	}

	lock.UnlockWriter();

	return true;
}

bool TryLockExclusive(std::shared_mutex& lock)
{
	if (!lock.try_lock())
	{
		return false;
	}

	lock.unlock();

	return true;
}

bool TryLockShared(SpinLock& lock)
{
	if (!lock.TryLockReader())
	{
		return false;
	}

	lock.UnlockReader();

	return true;
}

bool TryLockShared(std::shared_mutex& lock)
{
	if (!lock.try_lock_shared())
	{
		return false;
	}

	lock.unlock_shared();

	return true;
}


template <typename Lock>
LockState ProbeFromOtherThread(Lock& lock)
{
	LockState state;

	std::thread probe([&] {
		state.bExclusiveFree = TryLockExclusive(lock);
		state.bSharedFree = TryLockShared(lock);
	});
	probe.join();

	return state;
}

template <typename Lock>
void CheckModes()
{
	Lock lock;

	{
		UniqueLock guard(lock);
		static_assert(std::is_same_v<decltype(guard), LockGuard<ELockMode::Exclusive, Lock>>);
		CHECK(guard);
		CHECK(guard.GetLock() == &lock);

		const LockState state = ProbeFromOtherThread(lock);
		CHECK_FALSE(state.bExclusiveFree);
		CHECK_FALSE(state.bSharedFree);
	}

	{
		SharedLock guard(lock);
		static_assert(std::is_same_v<decltype(guard), LockGuard<ELockMode::Shared, Lock>>);

		const LockState state = ProbeFromOtherThread(lock);
		CHECK_FALSE(state.bExclusiveFree);
		CHECK(state.bSharedFree);
	}

	const LockState state = ProbeFromOtherThread(lock);
	CHECK(state.bExclusiveFree);
	CHECK(state.bSharedFree);
}

} // namespace

TEST_CASE("UniqueLock and SharedLock take the matching side of a SpinLock")
{
	CheckModes<SpinLock>();
}

TEST_CASE("UniqueLock and SharedLock take the matching side of a std::shared_mutex")
{
	CheckModes<std::shared_mutex>();
}

TEST_CASE("A disabled guard takes no lock")
{
	SpinLock spin_lock;
	std::shared_mutex mutex;

	{
		UniqueLock spin_guard(spin_lock, false);
		SharedLock mutex_guard(mutex, false);
		CHECK_FALSE(spin_guard);
		CHECK(!mutex_guard);
		CHECK(ProbeFromOtherThread(spin_lock).bExclusiveFree);
		CHECK(ProbeFromOtherThread(mutex).bExclusiveFree);
	}
}

TEST_CASE("Reset releases the lock early, and a moved guard hands its lock over")
{
	SpinLock first;
	SpinLock second;

	UniqueLock guard(first);
	guard.Reset(second);
	CHECK(ProbeFromOtherThread(first).bExclusiveFree);
	CHECK_FALSE(ProbeFromOtherThread(second).bExclusiveFree);

	UniqueLock moved(std::move(guard));
	CHECK_FALSE(guard);
	CHECK(moved.GetLock() == &second);

	moved.Reset();
	CHECK(ProbeFromOtherThread(second).bExclusiveFree);
}

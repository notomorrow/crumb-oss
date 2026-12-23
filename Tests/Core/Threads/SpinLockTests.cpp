// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>

#include <atomic>
#include <thread>
#include <vector>

namespace {

using namespace CR;

template <typename Function>
void RunOnThreads(uint32 thread_count, Function function)
{
	std::vector<std::thread> threads;

	for (uint32 index = 0; index < thread_count; ++index)
	{
		threads.emplace_back(function, index);
	}

	for (std::thread& thread : threads)
	{
		thread.join();
	}
}

} // namespace

TEST_CASE("SpinLock try-locks follow who holds it")
{
	SpinLock spin_lock;

	CHECK(spin_lock.TryLockWriter());
	CHECK_FALSE(spin_lock.TryLockWriter());
	CHECK_FALSE(spin_lock.TryLockReader());
	spin_lock.UnlockWriter();

	CHECK(spin_lock.TryLockReader());
	CHECK(spin_lock.TryLockReader());
	CHECK_FALSE(spin_lock.TryLockWriter());
	spin_lock.UnlockReader();
	spin_lock.UnlockReader();

	CHECK(spin_lock.TryLockWriter());
	spin_lock.UnlockWriter();
}

TEST_CASE("SpinLock keeps writers apart under contention")
{
	SpinLock spin_lock;
	uint64 counter = 0;

	RunOnThreads(8, [&](uint32) {
		for (uint32 round = 0; round < 20000; ++round)
		{
			UniqueLock lock(spin_lock);
			++counter;
		}
	});

	CHECK(counter == 8 * 20000);
}

TEST_CASE("SpinLock lets readers in together and never alongside a writer")
{
	SpinLock spin_lock;
	std::atomic<int32> readers = 0;
	std::atomic<int32> writers = 0;
	std::atomic<int32> most_readers = 0;
	std::atomic<bool> overlap = false;

	RunOnThreads(8, [&](uint32 thread_index) {
		for (uint32 round = 0; round < 5000; ++round)
		{
			if (thread_index == 0 && round % 16 == 0)
			{
				UniqueLock lock(spin_lock);
				const int32 now_writers = writers.fetch_add(1) + 1;

				if (now_writers != 1 || readers.load() != 0)
				{
					overlap = true;
				}

				writers.fetch_sub(1);
				continue;
			}

			SharedLock lock(spin_lock);
			const int32 now_readers = readers.fetch_add(1) + 1;

			if (writers.load() != 0)
			{
				overlap = true;
			}

			int32 most = most_readers.load();

			while (now_readers > most && !most_readers.compare_exchange_weak(most, now_readers))
			{
				continue;
			}

			std::this_thread::yield();
			readers.fetch_sub(1);
		}
	});

	CHECK_FALSE(overlap.load());
	CHECK(most_readers.load() > 1);
}

TEST_CASE("SpinLock lets a writer in while readers keep arriving")
{
	SpinLock spin_lock;
	std::atomic<bool> stop = false;
	std::atomic<bool> written = false;

	std::vector<std::thread> readers;

	for (uint32 index = 0; index < 4; ++index)
	{
		readers.emplace_back([&] {
			while (!stop.load())
			{
				SharedLock lock(spin_lock);
				std::this_thread::yield();
			}
		});
	}

	std::thread writer([&] {
		UniqueLock lock(spin_lock);
		written = true;
	});

	writer.join();
	stop = true;

	for (std::thread& reader : readers)
	{
		reader.join();
	}

	CHECK(written.load());
}

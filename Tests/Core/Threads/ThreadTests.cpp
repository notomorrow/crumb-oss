// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Threads/ThreadId.hpp>

#include <Shared/Deadline.hpp>
#include <Shared/DeathTest.hpp>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#if CR_PLATFORM_WINDOWS
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#endif

namespace {

using namespace CR;


const StaticThreadId gTIDThreadTestOther("ThreadTestOther");
const StaticThreadId gTIDThreadTestWorker("ThreadTestWorker");


class WorkThread final : public Thread<Scheduler>
{
public:
	explicit WorkThread(const ThreadId& id) : Thread<Scheduler>(id) {}

protected:
	void operator()() override
	{
		while (!IsStopping())
		{
			mScheduler.WaitForTasks(mbStopRequested);
			mScheduler.Flush();
		}

		mScheduler.Flush();
	}
};

} // namespace

TEST_CASE("Static thread ids each own a bit and combine into masks")
{
	CHECK(gTIDMain.IsStatic());
	CHECK(gTIDThreadTestWorker.IsStatic());
	CHECK(gTIDMain.GetStaticThreadIndex() != gTIDThreadTestWorker.GetStaticThreadIndex());
	CHECK((gTIDMain.GetValue() & gTIDThreadTestWorker.GetValue()) == 0);
	CHECK(gTIDMain.GetCategory() == ThreadCategory::None);

	const ThreadMask worker_or_other = gTIDThreadTestWorker | gTIDThreadTestOther;
	CHECK(IsThreadInMask(gTIDThreadTestWorker, worker_or_other));
	CHECK(IsThreadInMask(gTIDThreadTestOther, worker_or_other));
	CHECK_FALSE(IsThreadInMask(gTIDMain, worker_or_other));

	const ThreadId worker("TestWorker", ThreadCategory::Task);
	CHECK(worker.IsDynamic());
	CHECK(worker.GetCategory() == ThreadCategory::Task);
	CHECK(IsThreadInMask(worker, static_cast<ThreadMask>(ThreadCategory::Task)));
	CHECK_FALSE(IsThreadInMask(worker, worker_or_other));
	CHECK(IsThreadInMask(worker, gTIDThreadTestWorker | ThreadCategory::Task));
}

TEST_CASE("A thread runs with the id it was given")
{
	const ThreadId before = CurrentThreadId();
	std::atomic<bool> on_worker = false;
	std::atomic<bool> object_set = false;
	WorkThread thread(gTIDThreadTestWorker);
	thread.Start();

	Task<void> check = thread.GetScheduler().Enqueue([&]() {
		on_worker = IsOnThread(gTIDThreadTestWorker) && CurrentThreadId() == gTIDThreadTestWorker;
		object_set = CurrentThreadObject() == &thread;
	});

	check.Await();
	thread.Stop();
	thread.Join();

	CHECK(on_worker);
	CHECK(object_set);
	CHECK(CurrentThreadId() == before);
	CHECK_FALSE(IsOnThread(gTIDThreadTestWorker));
}

TEST_CASE("Work enqueued on a named thread runs there in order from each sender")
{
	WorkThread thread(gTIDThreadTestOther);
	thread.Start();

	constexpr int kSenders = 4;
	constexpr int kPerSender = 2000;
	SpinLock lock;
	Array<int> last_seen;
	last_seen.Resize(kSenders, -1);
	std::atomic<bool> ordered = true;
	std::atomic<bool> on_thread = true;
	std::vector<std::thread> senders;

	for (int sender = 0; sender < kSenders; ++sender)
	{
		senders.emplace_back([&, sender]() {
			for (int index = 0; index < kPerSender; ++index)
			{
				thread.GetScheduler().Enqueue(
					[&, sender, index]() {
						UniqueLock guard(lock);

						if (last_seen[sender] != index - 1)
						{
							ordered = false;
						}

						if (!IsOnThread(gTIDThreadTestOther))
						{
							on_thread = false;
						}

						last_seen[sender] = index;
					},
					TaskEnqueueFlags::FireAndForget);
			}
		});
	}

	for (std::thread& sender : senders)
	{
		sender.join();
	}

	Task<int> done = thread.GetScheduler().Enqueue([]() { return 7; });
	CHECK(done.Await() == 7);
	thread.Stop();
	thread.Join();

	CHECK(ordered);
	CHECK(on_thread);

	for (int sender = 0; sender < kSenders; ++sender)
	{
		CHECK(last_seen[sender] == kPerSender - 1);
	}
}

TEST_CASE("Stopping an idle thread never misses the wakeup")
{
	int stopped_in_time = 0;

	for (int round = 0; round < 200; ++round)
	{
		WorkThread thread(gTIDThreadTestOther);
		thread.Start();
		thread.Stop();
		const Deadline deadline(std::chrono::seconds(5));

		while (thread.IsRunning() && !deadline.Passed())
		{
			std::this_thread::yield();
		}

		if (!thread.IsRunning())
		{
			++stopped_in_time;
		}
		else
		{
			thread.GetScheduler().Enqueue([]() {}, TaskEnqueueFlags::FireAndForget);
		}

		thread.Join();
	}

	CHECK(stopped_in_time == 200);
}

TEST_CASE("Thread asserts fire off the expected thread")
{
#if CR_ASSERTS
	SetCurrentThreadId(gTIDMain);
	CHECK(Asserts("Must run on the render thread", []() {
		CR_ASSERT_ON_THREAD(gTIDThreadTestOther, "Must run on the render thread");
	}));
	CHECK_FALSE(Asserts("IsOnThread", []() { CR_ASSERT_ON_THREAD(gTIDMain); }));
	SetCurrentThreadId(ThreadId());
#endif
}

TEST_CASE("A named thread cancels work enqueued after it exits, and runs work again once restarted")
{
	WorkThread thread(gTIDThreadTestOther);
	thread.Start();
	thread.Stop();
	thread.Join();

	Task<int> late = thread.GetScheduler().Enqueue([]() { return 1; });
	CHECK(late.IsCompleted());
	CHECK(late.IsCancelled());

	thread.Start();
	Task<int> again = thread.GetScheduler().Enqueue([]() { return 2; });
	CHECK(again.Await() == 2);
	CHECK_FALSE(again.IsCancelled());
	thread.Stop();
	thread.Join();
}

#if CR_PLATFORM_WINDOWS

TEST_CASE("A thread name that has to be cut keeps its whole characters and is still set")
{
	String long_name;

	for (int32 index = 0; index < 62; ++index)
	{
		long_name.Append(StringView("a"));
	}

	long_name.Append(StringView("\xC3\xA9"));
	const StaticThreadId id{long_name.View()};
	std::wstring description;

	std::thread worker([&]() {
		SetCurrentThreadId(id);
		PWSTR text = nullptr;

		if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &text)) && text != nullptr)
		{
			description = text;
			LocalFree(text);
		}

		SetCurrentThreadId(ThreadId());
	});

	worker.join();

	CHECK(description == std::wstring(62, L'a'));
}

#endif

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Atomic.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Threads/TaskSystem.hpp>

#include <Shared/Deadline.hpp>
#include <Shared/DeathTest.hpp>
#include <Shared/ScopedThreadId.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace {

using namespace CR;


const StaticThreadId gTIDTaskTestOwner("TaskTestOwner");
const StaticThreadId gTIDTaskTestEnqueuer("TaskTestEnqueuer");

int64 SumBelow(TaskSystem& tasks, int64 count)
{
	if (count <= 4)
	{
		int64 sum = 0;

		for (int64 value = 0; value < count; ++value)
		{
			sum += value;
		}

		return sum;
	}

	const int64 half = count / 2;
	Task<int64> low = tasks.Enqueue([&tasks, half]() { return SumBelow(tasks, half); });
	Task<int64> high = tasks.Enqueue(
		[&tasks, half, count]() { return SumBelow(tasks, count - half) + half * (count - half); });

	return low.Await() + high.Await();
}

/// Runs its function when it is destroyed, so a test can look around while an executor is being freed.
struct RunOnDestroy
{
	Function<void()> OnDestroy;

	~RunOnDestroy()
	{
		OnDestroy();
	}
};

} // namespace

TEST_CASE("Tasks fan out to the workers and fan back in")
{
	TaskSystem tasks(TaskSystemDesc{4});
	std::atomic<int> sum = 0;
	Array<Task<void>> handles;

	for (int index = 1; index <= 1000; ++index)
	{
		handles.PushBack(tasks.Enqueue([&sum, index]() { sum.fetch_add(index); }));
	}

	AwaitAll(Span<Task<void>>(handles));
	CHECK(sum == 500500);

	for (const Task<void>& handle : handles)
	{
		CHECK(handle.IsCompleted());
		CHECK_FALSE(handle.IsCancelled());
	}
}

TEST_CASE("A task returns its result")
{
	TaskSystem tasks(TaskSystemDesc{2});
	Task<int> task = tasks.Enqueue([]() { return 41 + 1; });

	CHECK(task.Await() == 42);
	CHECK(task.GetTaskID().IsValid());
	CHECK(task.GetAssignedScheduler() != nullptr);
}

TEST_CASE("Tasks enqueued from many threads each run exactly once")
{
	TaskSystem tasks(TaskSystemDesc{4});
	constexpr int kSenders = 6;
	constexpr int kPerSender = 5000;
	std::vector<std::atomic<int>> runs(kSenders * kPerSender);
	std::vector<std::thread> senders;

	for (int sender = 0; sender < kSenders; ++sender)
	{
		senders.emplace_back([&tasks, &runs, sender]() {
			Array<Task<void>> handles;

			for (int index = 0; index < kPerSender; ++index)
			{
				const int id = sender * kPerSender + index;
				handles.PushBack(tasks.Enqueue([&runs, id]() { runs[id].fetch_add(1); }));
			}

			AwaitAll(Span<Task<void>>(handles));
		});
	}

	for (std::thread& sender : senders)
	{
		sender.join();
	}

	int wrong = 0;

	for (const std::atomic<int>& count : runs)
	{
		if (count != 1)
		{
			++wrong;
		}
	}

	CHECK(wrong == 0);
}

TEST_CASE("Tasks that enqueue and await tasks never deadlock, even with one worker")
{
	TaskSystem tasks(TaskSystemDesc{1});
	CHECK(SumBelow(tasks, 3000) == 3000ll * 2999ll / 2);

	Task<int64> first = tasks.Enqueue([&tasks]() { return SumBelow(tasks, 2000); });
	Task<int64> second = tasks.Enqueue([&tasks]() { return SumBelow(tasks, 2000); });
	CHECK(first.Await() + second.Await() == 2 * (2000ll * 1999ll / 2));
}

TEST_CASE("A waiting worker nests no deeper than the help cap, however many tasks are queued")
{
	constexpr int kNumChildren = 5000;

	for (const uint32 num_workers : {1u, 4u, 8u})
	{
		CAPTURE(num_workers);
		TaskSystem tasks(TaskSystemDesc{num_workers});
		std::atomic<uint32> max_depth = 0;
		static thread_local uint32 tDepth = 0;

		Task<void> root = tasks.Enqueue([&]() {
			++tDepth;
			Array<Task<void>> children;

			for (int index = 0; index < kNumChildren; ++index)
			{
				children.PushBack(tasks.Enqueue([&]() {
					++tDepth;
					AtomicStoreMax(max_depth, tDepth);
					tasks.Enqueue([]() {}).Await();
					--tDepth;
				}));
			}

			AwaitAll(Span<Task<void>>(children));
			--tDepth;
		});

		root.Await();
		CHECK(max_depth.load() <= kMaxTaskHelpDepth + 2);
	}
}

TEST_CASE("A batch runs its tasks then its chained batch")
{
	TaskSystem tasks(TaskSystemDesc{3});
	std::atomic<int> first_done = 0;
	std::atomic<bool> second_saw_all = true;
	std::atomic<int> completions = 0;

	TaskBatch first;
	TaskBatch second;

	for (int index = 0; index < 32; ++index)
	{
		first.AddTask([&first_done]() {
			std::this_thread::sleep_for(std::chrono::microseconds(50));
			first_done.fetch_add(1);
		});

		second.AddTask([&]() {
			if (first_done.load() != 32)
			{
				second_saw_all = false;
			}
		});
	}

	first.OnComplete = [&completions]() {
		completions.fetch_add(1);
	};
	second.OnComplete = [&completions]() {
		completions.fetch_add(10);
	};
	first.pNextBatch = &second;

	tasks.EnqueueBatch(&first);
	first.AwaitCompletion();

	CHECK(first.IsCompleted());
	CHECK(second.IsCompleted());
	CHECK(first_done == 32);
	CHECK(second_saw_all);
	CHECK(completions == 11);

	first.ResetState();
	CHECK(first.Executors.IsEmpty());
	CHECK(first.pNextBatch == nullptr);

	std::atomic<int> reused = 0;
	first.AddTask([&reused]() { reused.fetch_add(1); });
	tasks.EnqueueBatch(&first);
	first.AwaitCompletion();
	CHECK(reused == 1);
}

TEST_CASE("A batch can run blocking on the caller, and an empty batch completes at once")
{
	TaskSystem tasks(TaskSystemDesc{2});
	const std::thread::id caller = std::this_thread::get_id();
	std::atomic<bool> on_caller = true;
	int chained = 0;

	TaskBatch first;
	TaskBatch second;

	for (int index = 0; index < 4; ++index)
	{
		first.AddTask([&]() { on_caller = on_caller && std::this_thread::get_id() == caller; });
	}

	second.AddTask([&chained]() { ++chained; });
	first.pNextBatch = &second;
	first.ExecuteBlocking(true);

	CHECK(on_caller);
	CHECK(chained == 1);
	CHECK(first.IsCompleted());

	TaskBatch empty;
	bool completed = false;
	empty.OnComplete = [&completed]() {
		completed = true;
	};
	tasks.EnqueueBatch(&empty);
	empty.AwaitCompletion();
	CHECK(completed);
}

TEST_CASE("Awaiting an empty batch that was never enqueued returns at once")
{
	TaskBatch batch;
	batch.AwaitCompletion();

	CHECK(batch.IsCompleted());
}

TEST_CASE("ParallelForEach visits every index exactly once")
{
	TaskSystem tasks(TaskSystemDesc{4});
	std::vector<std::atomic<int>> visits(10007);

	tasks.ParallelForEach(static_cast<uint32>(visits.size()), [&visits](uint32 index) { visits[index].fetch_add(1); });

	int wrong = 0;

	for (const std::atomic<int>& count : visits)
	{
		if (count != 1)
		{
			++wrong;
		}
	}

	CHECK(wrong == 0);

	tasks.ParallelForEach(0, [](uint32) { FAIL("No index should run"); });

	std::vector<std::atomic<int>> batched(1000);
	std::atomic<uint32> highest_batch = 0;
	TaskBatch batch;
	tasks.ParallelForEach_Batch(batch, 7, 1000, [&](uint32 index, uint32 batch_index) {
		batched[index].fetch_add(1);
		uint32 seen = highest_batch.load();

		while (batch_index > seen && !highest_batch.compare_exchange_weak(seen, batch_index))
		{
		}
	});

	CHECK(batch.Executors.Size() == 7);
	tasks.EnqueueBatch(&batch);
	batch.AwaitCompletion();

	for (const std::atomic<int>& count : batched)
	{
		CHECK(count == 1);
	}

	CHECK(highest_batch == 6);

	batch.ResetState();
	tasks.ParallelForEach_Batch(batch, 7, 0, [](uint32, uint32) { FAIL("No index should run"); });
	CHECK(batch.Executors.IsEmpty());
}

TEST_CASE("Workers have task ids, and a waiter that isn't a task thread blocks")
{
	TaskSystem tasks(TaskSystemDesc{3});
	const std::thread::id waiter = std::this_thread::get_id();
	std::atomic<bool> ids_valid = true;
	std::atomic<int> on_workers = 0;
	std::atomic<int> on_waiter = 0;
	Array<Task<void>> handles;

	for (int index = 0; index < 200; ++index)
	{
		handles.PushBack(tasks.Enqueue([&]() {
			std::this_thread::sleep_for(std::chrono::microseconds(100));

			if (std::this_thread::get_id() == waiter)
			{
				on_waiter.fetch_add(1);
			}
			else if (IsOnThread(ThreadCategory::Task))
			{
				on_workers.fetch_add(1);
			}
			else
			{
				ids_valid = false;
			}
		}));
	}

	AwaitAll(Span<Task<void>>(handles));
	CHECK(ids_valid);
	CHECK(on_workers == 200);
	CHECK(on_waiter == 0);
	CHECK(tasks.GetPool(TaskThreadPoolName::Generic).NumThreads() == 3);
}

TEST_CASE("Fire-and-forget tasks and the background pool run")
{
	TaskSystem tasks(TaskSystemDesc{2, 1});
	std::atomic<int> ran = 0;

	for (int index = 0; index < 100; ++index)
	{
		Task<void> none = tasks.Enqueue(
			[&ran]() { ran.fetch_add(1); },
			TaskThreadPoolName::Generic,
			TaskEnqueueFlags::FireAndForget);
		CHECK_FALSE(none.IsValid());
	}

	Task<int> background = tasks.Enqueue([]() { return 5; }, TaskThreadPoolName::Background);
	CHECK(background.Await() == 5);

	const Deadline deadline(std::chrono::seconds(5));

	while (ran.load() != 100 && !deadline.Passed())
	{
		std::this_thread::yield();
	}

	CHECK(ran == 100);
}

TEST_CASE("Stopping with work still queued cancels it and never hangs")
{
	std::atomic<bool> started = false;
	std::atomic<bool> release = false;
	std::atomic<int> ran = 0;
	Array<Task<void>> queued;
	Task<void> blocker;

	{
		TaskSystem tasks(TaskSystemDesc{1});
		blocker = tasks.Enqueue([&started, &release]() {
			started = true;
			const Deadline deadline(std::chrono::seconds(5));

			while (!TaskThread::Current()->IsStopping() && !deadline.Passed())
			{
				std::this_thread::yield();
			}

			release = true;
		});

		for (int index = 0; index < 1000; ++index)
		{
			queued.PushBack(tasks.Enqueue([&ran]() { ran.fetch_add(1); }));
		}

		const Deadline start_deadline(std::chrono::seconds(5));

		while (!started.load() && !start_deadline.Passed())
		{
			std::this_thread::yield();
		}

		tasks.Stop();
		AwaitAll(Span<Task<void>>(queued));

		Task<void> late = tasks.Enqueue([&ran]() { ran.fetch_add(1000000); });
		late.Await();
		CHECK(late.IsCancelled());
	}

	CHECK(blocker.IsCompleted());
	int cancelled = 0;

	for (const Task<void>& handle : queued)
	{
		CHECK(handle.IsCompleted());

		if (handle.IsCancelled())
		{
			++cancelled;
		}
	}

	CHECK(release.load());
	CHECK(cancelled == 1000);
	CHECK(ran.load() == 0);
}

TEST_CASE("Timing fan-out and fan-in of ten thousand small tasks")
{
	TaskSystem tasks(TaskSystemDesc{4});
	std::atomic<int> sum = 0;
	Array<Task<void>> handles;
	handles.Reserve(10000);

	const auto start = std::chrono::steady_clock::now();

	for (int index = 0; index < 10000; ++index)
	{
		handles.PushBack(tasks.Enqueue([&sum]() { sum.fetch_add(1, std::memory_order_relaxed); }));
	}

	AwaitAll(Span<Task<void>>(handles));
	const auto enqueue_elapsed = std::chrono::steady_clock::now() - start;

	const auto parallel_start = std::chrono::steady_clock::now();
	tasks.ParallelForEach(10000, [&sum](uint32) { sum.fetch_add(1, std::memory_order_relaxed); });
	const auto parallel_elapsed = std::chrono::steady_clock::now() - parallel_start;

	const auto batch_start = std::chrono::steady_clock::now();
	TaskBatch batch;

	for (int index = 0; index < 10000; ++index)
	{
		batch.AddTask([&sum]() { sum.fetch_add(1, std::memory_order_relaxed); });
	}

	tasks.EnqueueBatch(&batch);
	batch.AwaitCompletion();
	const auto batch_elapsed = std::chrono::steady_clock::now() - batch_start;

	MESSAGE(
		"Enqueue and await 10000 tasks: "
	    << std::chrono::duration_cast<std::chrono::microseconds>(enqueue_elapsed).count()
	    << " us, ParallelForEach of 10000: "
	    << std::chrono::duration_cast<std::chrono::microseconds>(parallel_elapsed).count() << " us, a batch of 10000: "
	    << std::chrono::duration_cast<std::chrono::microseconds>(batch_elapsed).count() << " us");
	CHECK(sum == 30000);
}

TEST_CASE("An idle worker steals work queued behind a busy sibling")
{
	TaskSystem tasks(TaskSystemDesc{2});
	TaskThread& busy = tasks.GetPool(TaskThreadPoolName::Generic).GetThread(0);
	std::atomic<bool> started = false;
	std::atomic<bool> release = false;
	std::atomic<bool> ran = false;

	Task<void> blocker = busy.GetScheduler().Enqueue([&]() {
		started = true;

		while (!release.load())
		{
			std::this_thread::yield();
		}
	});

	const Deadline start_deadline(std::chrono::seconds(5));

	while (!started.load() && !start_deadline.Passed())
	{
		std::this_thread::yield();
	}

	Task<void> queued = busy.GetScheduler().Enqueue([&ran]() { ran = true; });
	const Deadline steal_deadline(std::chrono::seconds(5));

	while (!ran.load() && !steal_deadline.Passed())
	{
		std::this_thread::yield();
	}

	CHECK(ran.load());

	release = true;
	blocker.Await();
	queued.Await();
}

TEST_CASE("Work queued behind a busy sibling wakes an idle worker at once")
{
	TaskSystem tasks(TaskSystemDesc{2});
	std::atomic<TaskThread*> busy = nullptr;
	std::atomic<bool> release = false;

	Task<void> blocker = tasks.GetPool(TaskThreadPoolName::Generic).Enqueue([&]() {
		busy = TaskThread::Current();
		const Deadline release_deadline(std::chrono::seconds(20));

		while (!release.load() && !release_deadline.Passed())
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	});

	const Deadline start_deadline(std::chrono::seconds(5));

	while (busy.load() == nullptr && !start_deadline.Passed())
	{
		std::this_thread::yield();
	}

	REQUIRE(busy.load() != nullptr);

	std::vector<std::chrono::steady_clock::duration> waits;

	for (int round = 0; round < 9; ++round)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(5));

		std::atomic<std::chrono::steady_clock::duration> wait{};
		const std::chrono::steady_clock::time_point queued_at = std::chrono::steady_clock::now();
		Task<void> queued = busy.load()->GetScheduler().Enqueue(
			[&wait, queued_at]() { wait = std::chrono::steady_clock::now() - queued_at; });
		queued.Await();
		waits.push_back(wait.load());
	}

	release = true;
	blocker.Await();

	std::sort(waits.begin(), waits.end());
	CHECK(waits[waits.size() / 2] < std::chrono::milliseconds(20));
}

TEST_CASE("Running a batch blocking wakes a thread awaiting it")
{
	TaskSystem tasks(TaskSystemDesc{2});
	TaskBatch batch;
	batch.pPool = &tasks.GetPool(TaskThreadPoolName::Generic);
	std::atomic<bool> awaited = false;
	Task<void> waiter;

	batch.AddTask([&]() {
		waiter = tasks.Enqueue([&]() {
			batch.AwaitCompletion();
			awaited = true;
		});

		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	});

	batch.ExecuteBlocking();
	const Deadline deadline(std::chrono::seconds(5));

	while (!awaited.load() && !deadline.Passed())
	{
		std::this_thread::yield();
	}

	CHECK(awaited.load());

	waiter.Await();
}

TEST_CASE("A task system runs tasks again after it stops and starts")
{
	TaskSystem tasks(TaskSystemDesc{1});
	tasks.Stop();
	tasks.Start();

	Task<int> task = tasks.Enqueue([]() { return 5; });
	const int result = task.Await();

	CHECK_FALSE(task.IsCancelled());
	CHECK(result == 5);
}

TEST_CASE("AwaitAll skips fire-and-forget tasks")
{
	TaskSystem tasks(TaskSystemDesc{1});
	std::atomic<int> ran = 0;
	Array<Task<void>> handles;
	handles.PushBack(
		tasks.Enqueue([&ran]() { ran.fetch_add(1); }, TaskThreadPoolName::Generic, TaskEnqueueFlags::FireAndForget));
	handles.PushBack(tasks.Enqueue([&ran]() { ran.fetch_add(1); }));

	AwaitAll(Span<Task<void>>(handles));
	const Deadline deadline(std::chrono::seconds(5));

	while (ran.load() != 2 && !deadline.Passed())
	{
		std::this_thread::yield();
	}

	CHECK(ran.load() == 2);
}

TEST_CASE("A batch reads its next batch when it is enqueued, so one set later never runs")
{
	TaskSystem tasks(TaskSystemDesc{2});
	std::atomic<int> second_ran = 0;
	TaskBatch first;
	TaskBatch second;
	first.AddTask([]() {});
	second.AddTask([&second_ran]() { second_ran.fetch_add(1); });

	tasks.EnqueueBatch(&first);
	first.pNextBatch = &second;
	first.AwaitCompletion();

	CHECK(first.IsCompleted());
	CHECK(second_ran == 0);
	CHECK(second.IsCompleted());
}

TEST_CASE("CancelTask and DequeueBatch take queued work out and complete it as cancelled")
{
	TaskSystem tasks(TaskSystemDesc{1});
	std::atomic<bool> started = false;
	std::atomic<bool> release = false;
	std::atomic<int> ran = 0;

	Task<void> blocker = tasks.Enqueue([&]() {
		started = true;
		const Deadline deadline(std::chrono::seconds(5));

		while (!release.load() && !deadline.Passed())
		{
			std::this_thread::yield();
		}
	});

	const Deadline start_deadline(std::chrono::seconds(5));

	while (!started.load() && !start_deadline.Passed())
	{
		std::this_thread::yield();
	}

	Task<void> single = tasks.Enqueue([&ran]() { ran.fetch_add(1); });
	const TaskRef single_ref{single.GetTaskID(), single.GetAssignedScheduler()};

	std::atomic<int> completions = 0;
	std::atomic<int> next_completions = 0;
	TaskBatch next_batch;
	next_batch.OnComplete = [&next_completions]() {
		next_completions.fetch_add(1);
	};
	next_batch.AddTask([&ran]() { ran.fetch_add(1); });

	TaskBatch batch;
	batch.pNextBatch = &next_batch;
	batch.OnComplete = [&completions]() {
		completions.fetch_add(1);
	};

	for (int index = 0; index < 8; ++index)
	{
		batch.AddTask([&ran]() { ran.fetch_add(1); });
	}

	tasks.EnqueueBatch(&batch);

	CHECK(tasks.CancelTask(single_ref));
	CHECK(single.IsCancelled());
	CHECK_FALSE(tasks.CancelTask(single_ref));

	const Array<bool> dequeued = tasks.DequeueBatch(&batch);
	CHECK(dequeued.Size() == 8);

	for (bool result : dequeued)
	{
		CHECK(result);
	}

	release = true;
	batch.AwaitCompletion();
	blocker.Await();

	std::atomic<bool> next_awaited = false;
	std::thread next_waiter([&]() {
		next_batch.AwaitCompletion();
		next_awaited = true;
	});

	const Deadline next_deadline(std::chrono::seconds(10));

	while (!next_awaited.load() && !next_deadline.Passed())
	{
		std::this_thread::yield();
	}

	CHECK(next_awaited.load());
	CHECK(next_batch.HasCancelledTask());
	CHECK(next_batch.IsCompleted());

	if (!next_awaited.load())
	{
		next_batch.ExecuteBlocking();
	}

	next_waiter.join();

	CHECK(ran == 0);
	CHECK(completions == 0);
	CHECK(next_completions == 0);
	CHECK_FALSE(blocker.IsCancelled());
}

TEST_CASE("A scheduler knows who enqueued its work, and takes ownership of a replacement executor")
{
	Scheduler scheduler;
	scheduler.SetOwnerThread(gTIDTaskTestOwner);
	ScopedThreadId enqueuer_role(gTIDTaskTestEnqueuer);

	std::atomic<int> original_ran = 0;
	std::atomic<int> replacement_ran = 0;
	TaskExecutorInstance<void> original([&original_ran]() { original_ran.fetch_add(1); });
	TaskCompleteNotifier notifier;
	notifier.SetTargetValue(1);
	const TaskID id = scheduler.EnqueueTaskExecutor(&original, &notifier, nullptr, false);

	CHECK(scheduler.HasWorkAssignedFromThread(gTIDTaskTestEnqueuer));
	CHECK_FALSE(scheduler.HasWorkAssignedFromThread(gTIDMain));

	auto* replacement = new TaskExecutorInstance<void>([&replacement_ran]() { replacement_ran.fetch_add(1); });
	CHECK(scheduler.TakeOwnershipOfTask(id, replacement));
	scheduler.Flush();

	CHECK(original_ran == 0);
	CHECK(replacement_ran == 1);
	CHECK_FALSE(scheduler.HasWorkAssignedFromThread(gTIDTaskTestEnqueuer));
	CHECK_FALSE(scheduler.Dequeue(id));
}

TEST_CASE("Replacing a task's executor frees the old one outside the scheduler's lock")
{
	Scheduler scheduler;
	scheduler.SetOwnerThread(gTIDTaskTestOwner);
	ScopedThreadId enqueuer_role(gTIDTaskTestEnqueuer);

	std::atomic<bool> freeing = false;
	std::atomic<bool> answered = false;
	bool answered_while_freeing = false;

	std::thread reader([&]() {
		const Deadline deadline(std::chrono::seconds(5));

		while (!freeing.load() && !deadline.Passed())
		{
			std::this_thread::yield();
		}

		(void)scheduler.HasWorkAssignedFromThread(gTIDMain);
		answered = true;
	});

	UniquePtr<RunOnDestroy> probe = MakeUnique<RunOnDestroy>([&]() {
		freeing = true;
		const Deadline deadline(std::chrono::seconds(2));

		while (!answered.load() && !deadline.Passed())
		{
			std::this_thread::yield();
		}

		answered_while_freeing = answered.load();
	});

	auto* original = new TaskExecutorInstance<void>([probe = std::move(probe)]() {});
	const TaskID id = scheduler.EnqueueTaskExecutor(original, &original->GetNotifier(), nullptr, true);

	CHECK(scheduler.TakeOwnershipOfTask(id, new TaskExecutorInstance<void>([]() {})));
	reader.join();
	scheduler.Flush();

	CHECK(freeing.load());
	CHECK(answered_while_freeing);
}

#if CR_ASSERTS
TEST_CASE("A named thread waiting on work queued on its own scheduler asserts")
{
	CHECK(Asserts("dependent on the current thread", []() {
		Scheduler scheduler;
		scheduler.SetOwnerThread(gTIDTaskTestOwner);
		SetCurrentThreadId(gTIDTaskTestOwner);
		Task<int> task = scheduler.Enqueue([]() { return 1; });
		task.Await();
	}));
}
#endif

TEST_CASE("CancelTask finds every queued task wherever it sits in the queue")
{
	constexpr uint32 kNumQueued = 64;

	TaskSystem tasks(TaskSystemDesc{1});
	std::atomic<bool> started = false;
	std::atomic<bool> release = false;
	std::atomic<int> ran = 0;

	Task<void> blocker = tasks.Enqueue([&]() {
		started = true;
		const Deadline deadline(std::chrono::seconds(5));

		while (!release.load() && !deadline.Passed())
		{
			std::this_thread::yield();
		}
	});

	const Deadline start_deadline(std::chrono::seconds(5));

	while (!started.load() && !start_deadline.Passed())
	{
		std::this_thread::yield();
	}

	Array<Task<void>> queued;

	for (uint32 index = 0; index < kNumQueued; ++index)
	{
		queued.PushBack(tasks.Enqueue([&ran]() { ran.fetch_add(1); }));
	}

	for (uint32 step = 0; step < kNumQueued; ++step)
	{
		const uint32 index = (step * 37) % kNumQueued;
		const TaskRef ref{queued[index].GetTaskID(), queued[index].GetAssignedScheduler()};

		CAPTURE(index);
		CHECK(tasks.CancelTask(ref));
		CHECK(queued[index].IsCancelled());
		CHECK_FALSE(tasks.CancelTask(ref));
	}

	release = true;
	blocker.Await();

	CHECK(ran == 0);
	CHECK_FALSE(blocker.IsCancelled());
}

TEST_CASE("Timing a task awaiting a hundred thousand children that each await a subtask")
{
	constexpr int kNumChildren = 100000;

	TaskSystem tasks(TaskSystemDesc{4});
	std::atomic<int> finished = 0;

	const auto start = std::chrono::steady_clock::now();

	Task<void> root = tasks.Enqueue([&]() {
		Array<Task<void>> children;
		children.Reserve(kNumChildren);

		for (int index = 0; index < kNumChildren; ++index)
		{
			children.PushBack(tasks.Enqueue([&finished, &tasks]() {
				tasks.Enqueue([]() {}).Await();
				finished.fetch_add(1, std::memory_order_relaxed);
			}));
		}

		AwaitAll(Span<Task<void>>(children));
	});

	root.Await();
	const auto elapsed = std::chrono::steady_clock::now() - start;

	MESSAGE(
		"A root awaiting " << kNumChildren << " awaiting children on 4 workers: "
	                       << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() << " ms");
	CHECK(finished == kNumChildren);
}

TEST_CASE("Priority workers run their start call once each, before any task")
{
	struct StartLog
	{
		SpinLock Lock;
		Array<uint32> Indices;
		std::atomic<uint32> NumTasksBeforeStart = 0;
	};

	StartLog log;
	TaskSystemDesc desc;
	desc.NumPriorityWorkers = 3;
	desc.OnPriorityWorkerStart = [&log](uint32 index) {
		UniqueLock lock(log.Lock);
		log.Indices.PushBack(index);
	};

	{
		TaskSystem tasks(std::move(desc));
		TaskThreadPool& pool = tasks.GetPool(TaskThreadPoolName::Priority);
		CHECK(pool.NumThreads() == 3);

		TaskBatch batch;
		batch.pPool = &pool;

		for (uint32 index = 0; index < 32; ++index)
		{
			batch.AddTask([&log]() {
				UniqueLock lock(log.Lock);

				if (log.Indices.Size() == 0)
				{
					log.NumTasksBeforeStart.fetch_add(1);
				}
			});
		}

		tasks.EnqueueBatch(&batch);
		batch.AwaitCompletion();
	}

	CHECK(log.NumTasksBeforeStart.load() == 0);
	REQUIRE(log.Indices.Size() == 3);
	CHECK(Contains(log.Indices, 0u));
	CHECK(Contains(log.Indices, 1u));
	CHECK(Contains(log.Indices, 2u));
}

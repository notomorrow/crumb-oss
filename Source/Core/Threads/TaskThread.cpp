// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/TaskThread.hpp>

#include <Core/Format.hpp>
#include <Core/Threads/SpinBackoff.hpp>

namespace CR {

namespace {

constexpr uint32 kIdleStealIntervalMs = 100;

thread_local TaskThread* tCurrentTaskThread = nullptr;

thread_local uint32 tHelpDepth = 0;

bool TryTakeAwaited(Span<const TaskRef> awaited, ScheduledTask& out_task)
{
	for (const TaskRef& ref : awaited)
	{
		if (!ref.IsValid() || GetOwnerPool(ref.pAssignedScheduler) == nullptr)
		{
			continue;
		}

		if (static_cast<Scheduler*>(ref.pAssignedScheduler)->TryTake(ref.Id, out_task))
		{
			return true;
		}
	}

	return false;
}

void RunHelped(ScheduledTask& task)
{
	++tHelpDepth;
	task.Execute();
	--tHelpDepth;
}

} // namespace

TaskThread::TaskThread(const ThreadId& id, ThreadPriorityValue priority) : Thread<Scheduler>(id, priority) {}

TaskThread* TaskThread::Current()
{
	return tCurrentTaskThread;
}

void TaskThread::SetOwnerPool(TaskThreadPool* pool)
{
	mpOwnerPool = pool;
	mScheduler.SetOwnerPool(pool);
}

bool TaskThread::IsFree() const
{
	return NumTasks() == 0 && !mbExecuting.load(std::memory_order_acquire);
}

void TaskThread::operator()()
{
	tCurrentTaskThread = this;
	mpOwnerPool->RunThreadStart(mThreadIndex);

	while (!IsStopping())
	{
		ScheduledTask task;

		if (mScheduler.TryPop(task) || mpOwnerPool->TryStealTask(this, task))
		{
			mbExecuting.store(true, std::memory_order_release);
			task.Execute();
			mbExecuting.store(false, std::memory_order_release);
			continue;
		}

		mScheduler.WaitForTasks(mbStopRequested, kIdleStealIntervalMs);
	}

	tCurrentTaskThread = nullptr;
}

TaskThreadPool::TaskThreadPool(
	StringView base_name,
	uint32 num_threads,
	ThreadPriorityValue priority,
	Function<void(uint32)> on_thread_start)
	: mOnThreadStart(std::move(on_thread_start))
{
	for (uint32 index = 0; index < num_threads; ++index)
	{
		const String name = Format("{}{}", base_name, index);
		UniquePtr<TaskThread> thread = MakeUnique<TaskThread>(
			ThreadId(StringView(name), ThreadCategory::Task),
			priority);
		thread->SetOwnerPool(this);
		thread->SetThreadIndex(index);
		mThreads.PushBack(std::move(thread));
	}
}

TaskThreadPool::~TaskThreadPool()
{
	Stop();
}

void TaskThreadPool::RunThreadStart(uint32 thread_index)
{
	if (mOnThreadStart)
	{
		mOnThreadStart(thread_index);
	}
}

void TaskThreadPool::Start()
{
	CR_ASSERT(!IsRunning(), "A task thread pool was started twice");

	mbRunning.store(true, std::memory_order_release);

	for (UniquePtr<TaskThread>& thread : mThreads)
	{
		thread->Start();
	}
}

void TaskThreadPool::Stop()
{
	if (!mbRunning.exchange(false, std::memory_order_acq_rel))
	{
		return;
	}

	for (UniquePtr<TaskThread>& thread : mThreads)
	{
		thread->Stop();
	}

	for (UniquePtr<TaskThread>& thread : mThreads)
	{
		thread->Join();
	}

	mWakeEpoch.Value.fetch_add(1, std::memory_order_seq_cst);
	mWakeEpoch.Value.notify_all();
}

TaskThread* TaskThreadPool::GetNextTaskThread()
{
	const uint32 count = NumThreads();
	CR_ASSERT(count > 0, "A task thread pool has no threads");

	const ThreadId current_id = CurrentThreadId();
	ThreadBase* current = CurrentThreadObject();
	const uint32 start = mCycle.Value.fetch_add(1, std::memory_order_relaxed);
	TaskThread* fallback = nullptr;

	for (uint32 offset = 0; offset < count; ++offset)
	{
		TaskThread* candidate = mThreads[(start + offset) % count].Get();

		if (candidate->Id() == current_id)
		{
			continue;
		}

		if (current != nullptr && current->GetScheduler().HasWorkAssignedFromThread(candidate->Id()))
		{
			continue;
		}

		if (candidate->IsFree())
		{
			return candidate;
		}

		if (fallback == nullptr)
		{
			fallback = candidate;
		}
	}

	if (fallback != nullptr)
	{
		return fallback;
	}

	if (TaskThread* self = TaskThread::Current(); self != nullptr && self->GetOwnerPool() == this)
	{
		return self;
	}

	return mThreads[start % count].Get();
}

bool TaskThreadPool::HasQueuedWork() const
{
	for (const UniquePtr<TaskThread>& thread : mThreads)
	{
		if (thread->NumTasks() > 0)
		{
			return true;
		}
	}

	return false;
}

void TaskThreadPool::WakeIdleWorker(const Scheduler* excluded)
{
	const uint32 count = NumThreads();

	if (count <= 1)
	{
		return;
	}

	const uint32 start = mCycle.Value.fetch_add(1, std::memory_order_relaxed);

	for (uint32 offset = 0; offset < count; ++offset)
	{
		Scheduler& scheduler = mThreads[(start + offset) % count]->GetScheduler();

		if (&scheduler != excluded && scheduler.TryWakeOwner())
		{
			return;
		}
	}
}

bool TaskThreadPool::TryStealTask(TaskThread* thief, ScheduledTask& out_task)
{
	const uint32 count = NumThreads();
	const uint32 start = mCycle.Value.load(std::memory_order_relaxed);

	for (uint32 offset = 0; offset < count; ++offset)
	{
		TaskThread* thread = mThreads[(start + offset) % count].Get();

		if (thread != thief && thread->GetScheduler().TryStealFrom(out_task))
		{
			return true;
		}
	}

	return false;
}

void TaskThreadPool::WakePoolWaiters()
{
	if (mNumPoolWaiters.Value.load(std::memory_order_seq_cst) == 0)
	{
		return;
	}

	mWakeEpoch.Value.fetch_add(1, std::memory_order_seq_cst);
	mWakeEpoch.Value.notify_all();
}

void AssertNotDependentOnCurrentThread(const SchedulerBase* scheduler)
{
	if (scheduler != nullptr && scheduler->GetOwnerThread() == CurrentThreadId() && TaskThread::Current() == nullptr)
	{
		AssertFailed(
			"AssertNotDependentOnCurrentThread",
			__FILE__,
			__LINE__,
			"Cannot wait on a task that is dependent on the current thread");
	}
}

void RunTasksUntilSignalled(TaskCompleteNotifier& notifier, TaskThreadPool* pool, Span<const TaskRef> awaited)
{
	TaskThread* self = TaskThread::Current();

	if (pool == nullptr || self == nullptr)
	{
		notifier.WaitForSignal();
		return;
	}

	while (!notifier.IsInSignalState())
	{
		ScheduledTask task;

		if (TryTakeAwaited(awaited, task))
		{
			RunHelped(task);
			continue;
		}

		if (tHelpDepth >= kMaxTaskHelpDepth)
		{
			notifier.WaitForSignal();
			return;
		}

		if (self->GetScheduler().TryStealFrom(task) || pool->TryStealTask(self, task))
		{
			RunHelped(task);
			continue;
		}

		pool->mNumPoolWaiters.Value.fetch_add(1, std::memory_order_seq_cst);
		notifier.AddPoolWaiter();
		const uint32 epoch = pool->mWakeEpoch.Value.load(std::memory_order_seq_cst);

		if (!notifier.IsInSignalState() && self->NumTasks() == 0 && !pool->HasQueuedWork() && pool->IsRunning())
		{
			pool->mWakeEpoch.Value.wait(epoch, std::memory_order_seq_cst);
		}

		notifier.RemovePoolWaiter();
		pool->mNumPoolWaiters.Value.fetch_sub(1, std::memory_order_seq_cst);

		if (!pool->IsRunning())
		{
			notifier.WaitForSignal();
		}
	}
}

void TaskBase::Await_Internal()
{
	CR_ASSERT(mpExecutor != nullptr, "Awaiting a task that was never enqueued");

	SchedulerBase* scheduler = mpExecutor->GetAssignedScheduler();
	AssertNotDependentOnCurrentThread(scheduler);

	const TaskRef awaited{mpExecutor->GetTaskID(), scheduler};
	RunTasksUntilSignalled(mpExecutor->GetNotifier(), GetOwnerPool(scheduler), Span<const TaskRef>(&awaited, 1));

	SpinBackoff spin;

	while (!mpExecutor->IsCompleted())
	{
		spin.Wait();
	}
}

} // namespace CR

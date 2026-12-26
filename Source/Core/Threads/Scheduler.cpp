// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/Scheduler.hpp>

#include <Core/Atomic.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/TaskThread.hpp>

namespace CR {

namespace {

void FinishScheduledTask(ScheduledTask& task, bool cancelled)
{
	TaskExecutorBase* executor = task.pExecutor;
	TaskThreadPool* pool = GetOwnerPool(executor->GetAssignedScheduler());
	const bool owns_executor = task.bOwnsExecutor;

	const bool wake_pool_waiters = executor->Complete(task.pNotifier, task.pOnSignalled, cancelled);

	if (owns_executor)
	{
		delete executor;
	}

	if (wake_pool_waiters && pool != nullptr)
	{
		pool->WakePoolWaiters();
	}
}

} // namespace

bool TaskExecutorBase::Complete(TaskCompleteNotifier* notifier, Function<void()>* on_signalled, bool cancelled)
{
	mbCancelled.store(cancelled, std::memory_order_release);
	bool wake_pool_waiters = false;

	if (notifier != &mNotifier)
	{
		wake_pool_waiters = mNotifier.Release(1, nullptr);
	}

	wake_pool_waiters = notifier->Release(1, on_signalled) || wake_pool_waiters;
	mbCompleted.store(true, std::memory_order_release);

	return wake_pool_waiters;
}

TaskThreadPool* GetOwnerPool(SchedulerBase* scheduler)
{
	if (scheduler == nullptr)
	{
		return nullptr;
	}

	return scheduler->GetOwnerPool();
}

void ScheduledTask::Execute()
{
	pExecutor->Execute();
	FinishScheduledTask(*this, false);
}

void ScheduledTask::Cancel()
{
	FinishScheduledTask(*this, true);
}

Scheduler::~Scheduler()
{
	CancelAll();
}

TaskID Scheduler::EnqueueTaskExecutorDeferred(
	TaskExecutorBase* executor,
	TaskCompleteNotifier* notifier,
	Function<void()>* on_signalled,
	bool owns_executor)
{
	const ScheduledTask task{executor, notifier, on_signalled, owns_executor};
	TaskID id;

	{
		UniqueLock lock(mLock);
		executor->SetAssignedScheduler(this);
		executor->SetInitiatorThreadId(CurrentThreadId());

		if (!mbStopped)
		{
			id.Value = ++mIdCounter;

			if (id.Value == 0)
			{
				id.Value = ++mIdCounter;
			}

			executor->SetTaskID(id);

			if (mHead > 0 && mQueue.Size() == mQueue.Capacity())
			{
				mQueue.EraseAt(0, mHead);
				mHead = 0;
			}

			mQueue.PushBack(task);
			mNumEnqueued.fetch_add(1, std::memory_order_seq_cst);
		}
	}

	if (!id.IsValid())
	{
		ScheduledTask cancelled = task;
		cancelled.Cancel();
	}

	return id;
}

void Scheduler::WakeAfterEnqueue()
{
	mWakeCounter.fetch_add(1, std::memory_order_seq_cst);

	if (mbOwnerWaiting.load(std::memory_order_seq_cst))
	{
		AtomicNotifyOne(mWakeCounter);
	}
	else if (TaskThreadPool* pool = GetOwnerPool())
	{
		pool->WakeIdleWorker(this);
	}
}

TaskID Scheduler::EnqueueTaskExecutor(
	TaskExecutorBase* executor,
	TaskCompleteNotifier* notifier,
	Function<void()>* on_signalled,
	bool owns_executor)
{
	const TaskID id = EnqueueTaskExecutorDeferred(executor, notifier, on_signalled, owns_executor);

	if (!id.IsValid())
	{
		return id;
	}

	WakeAfterEnqueue();

	if (TaskThreadPool* pool = GetOwnerPool())
	{
		pool->WakePoolWaiters();
	}

	return id;
}

size_t Scheduler::FindQueued(TaskID id) const
{
	for (size_t index = mQueue.Size(); index > mHead; --index)
	{
		if (mQueue[index - 1].pExecutor->GetTaskID() == id)
		{
			return index - 1;
		}
	}

	return mQueue.Size();
}

bool Scheduler::Dequeue(TaskID id)
{
	ScheduledTask task;

	if (!TryTake(id, task))
	{
		return false;
	}

	task.Cancel();

	return true;
}

bool Scheduler::TryTake(TaskID id, ScheduledTask& out_task)
{
	if (!id.IsValid())
	{
		return false;
	}

	UniqueLock lock(mLock);
	const size_t index = FindQueued(id);

	if (index == mQueue.Size())
	{
		return false;
	}

	out_task = mQueue[index];
	mQueue.EraseAt(index);
	mNumEnqueued.fetch_sub(1, std::memory_order_seq_cst);

	if (mHead == mQueue.Size())
	{
		mQueue.Clear();
		mHead = 0;
	}

	return true;
}

bool Scheduler::TakeOwnershipOfTask(TaskID id, TaskExecutorBase* executor)
{
	CR_ASSERT(CurrentThreadId() != GetOwnerThread(), "A scheduler's owner thread took ownership of its own task");
	CR_ASSERT(id.IsValid() && executor != nullptr, "Taking ownership of a task needs its id and an executor");

	TaskExecutorBase* old_executor = nullptr;

	{
		UniqueLock lock(mLock);
		const size_t index = FindQueued(id);
		CR_ASSERT(index != mQueue.Size(), "Taking ownership of a task that isn't queued");

		ScheduledTask& task = mQueue[index];

		if (task.bOwnsExecutor)
		{
			CR_ASSERT(task.pExecutor != executor, "A scheduler already owns this executor");
			old_executor = task.pExecutor;
		}

		executor->SetAssignedScheduler(this);
		executor->SetTaskID(id);
		task.pExecutor = executor;
		task.pNotifier = &executor->GetNotifier();
		task.bOwnsExecutor = true;
	}

	delete old_executor;

	return true;
}

bool Scheduler::HasWorkAssignedFromThread(const ThreadId& thread_id) const
{
	SharedLock lock(mLock);

	for (size_t index = mHead; index < mQueue.Size(); ++index)
	{
		if (mQueue[index].pExecutor->GetInitiatorThreadId() == thread_id)
		{
			return true;
		}
	}

	return false;
}

uint32 Scheduler::NumEnqueued() const
{
	return mNumEnqueued.load(std::memory_order_seq_cst);
}

void Scheduler::RequestStop()
{
	mWakeCounter.fetch_add(1, std::memory_order_seq_cst);
	AtomicNotifyAll(mWakeCounter);
}

bool Scheduler::TryWakeOwner()
{
	if (!mbOwnerWaiting.load(std::memory_order_seq_cst))
	{
		return false;
	}

	mWakeCounter.fetch_add(1, std::memory_order_seq_cst);
	AtomicNotifyOne(mWakeCounter);

	return true;
}

bool Scheduler::TryPop(ScheduledTask& out_task)
{
	if (NumEnqueued() == 0)
	{
		return false;
	}

	UniqueLock lock(mLock);

	if (mHead == mQueue.Size())
	{
		return false;
	}

	out_task = mQueue[mHead];
	++mHead;
	mNumEnqueued.fetch_sub(1, std::memory_order_seq_cst);

	if (mHead == mQueue.Size())
	{
		mQueue.Clear();
		mHead = 0;
	}

	return true;
}

bool Scheduler::TryStealFrom(ScheduledTask& out_task)
{
	if (NumEnqueued() == 0)
	{
		return false;
	}

	UniqueLock lock(mLock);

	if (mHead == mQueue.Size())
	{
		return false;
	}

	out_task = mQueue.Back();
	mQueue.PopBack();
	mNumEnqueued.fetch_sub(1, std::memory_order_seq_cst);

	if (mHead == mQueue.Size())
	{
		mQueue.Clear();
		mHead = 0;
	}

	return true;
}

void Scheduler::WaitForTasks(const std::atomic<bool>& stop_requested, uint32 timeout_ms)
{
	const uint32 wait_ms = timeout_ms == 0 ? kAtomicWaitForever : timeout_ms;
	TaskThreadPool* pool = GetOwnerPool();
	mbOwnerWaiting.store(true, std::memory_order_seq_cst);

	for (;;)
	{
		const uint32 counter = mWakeCounter.load(std::memory_order_seq_cst);

		if (stop_requested.load(std::memory_order_seq_cst) ||
		    NumEnqueued() > 0 ||
		    (pool != nullptr && pool->HasQueuedWork()))
		{
			break;
		}

		if (!AtomicWaitFor(mWakeCounter, counter, wait_ms))
		{
			break;
		}
	}

	mbOwnerWaiting.store(false, std::memory_order_seq_cst);
}

void Scheduler::AcceptAll(Array<ScheduledTask>& out_tasks)
{
	UniqueLock lock(mLock);
	mNumEnqueued.store(0, std::memory_order_seq_cst);

	for (size_t index = mHead; index < mQueue.Size(); ++index)
	{
		out_tasks.PushBack(mQueue[index]);
	}

	mQueue.Clear();
	mHead = 0;
}

void Scheduler::Flush()
{
	Array<ScheduledTask> tasks;
	AcceptAll(tasks);

	for (ScheduledTask& task : tasks)
	{
		task.Execute();
	}
}

void Scheduler::CancelAll()
{
	Array<ScheduledTask> tasks;

	{
		UniqueLock lock(mLock);
		mbStopped = true;
	}

	AcceptAll(tasks);

	for (ScheduledTask& task : tasks)
	{
		task.Cancel();
	}
}

void Scheduler::Reopen()
{
	UniqueLock lock(mLock);
	mbStopped = false;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/TaskSystem.hpp>

#include <Core/Threads/SpinBackoff.hpp>

namespace CR {

bool TaskBatch::IsCompleted() const
{
	if (NumEnqueued == 0)
	{
		return true;
	}

	if (!mbDispatched.load(std::memory_order_acquire) || !Notifier.IsInSignalState())
	{
		return false;
	}

	for (const TaskExecutorInstance<void>& executor : Executors)
	{
		if (!executor.IsCompleted())
		{
			return false;
		}
	}

	return true;
}

void TaskBatch::AwaitCompletion()
{
	if (Executors.IsEmpty() && !mbDispatched.load(std::memory_order_acquire))
	{
		return;
	}

	SpinBackoff spin;

	while (!mbDispatched.load(std::memory_order_acquire))
	{
		if (mbSkipped.load(std::memory_order_acquire))
		{
			return;
		}

		spin.Wait();
	}

	CR_ASSERT(NumEnqueued == Executors.Size(), "Awaiting a task batch that wasn't enqueued");

	for (const TaskRef& task_ref : TaskRefs)
	{
		AssertNotDependentOnCurrentThread(task_ref.pAssignedScheduler);
	}

	RunTasksUntilSignalled(Notifier, pPool, Span<const TaskRef>(TaskRefs.Data(), TaskRefs.Size()));

	for (const TaskExecutorInstance<void>& executor : Executors)
	{
		SpinBackoff completion_spin;

		while (!executor.IsCompleted())
		{
			completion_spin.Wait();
		}
	}

	if (mpEnqueuedNextBatch != nullptr && !HasCancelledTask())
	{
		mpEnqueuedNextBatch->AwaitCompletion();
	}
}

void TaskBatch::SkipChain()
{
	mbSkipped.store(true, std::memory_order_release);

	if (pNextBatch != nullptr)
	{
		pNextBatch->SkipChain();
	}
}

bool TaskBatch::HasCancelledTask() const
{
	if (mbSkipped.load(std::memory_order_acquire))
	{
		return true;
	}

	for (const TaskExecutorInstance<void>& executor : Executors)
	{
		if (executor.IsCancelled())
		{
			return true;
		}
	}

	return false;
}

void TaskBatch::ExecuteBlocking(bool execute_dependent_batches)
{
	NumEnqueued = static_cast<uint32>(Executors.Size());
	Notifier.SetTargetValue(NumEnqueued);
	mpEnqueuedNextBatch = execute_dependent_batches ? pNextBatch : nullptr;
	mbDispatched.store(true, std::memory_order_release);

	for (TaskExecutorInstance<void>& executor : Executors)
	{
		executor.Execute();

		if (executor.Complete(&Notifier, nullptr, false) && pPool != nullptr)
		{
			pPool->WakePoolWaiters();
		}
	}

	if (OnComplete)
	{
		OnComplete();
	}

	if (mpEnqueuedNextBatch != nullptr)
	{
		mpEnqueuedNextBatch->ExecuteBlocking(true);
	}
}

void TaskBatch::ResetState()
{
	CR_ASSERT(IsCompleted(), "Resetting a task batch before it completed");

	Notifier.Reset();
	NumEnqueued = 0;
	Executors.Clear();
	TaskRefs.Clear();
	pNextBatch = nullptr;
	mpEnqueuedNextBatch = nullptr;
	OnComplete = Function<void()>();
	mOnSignalled = Function<void()>();
	mbDispatched.store(false, std::memory_order_release);
	mbSkipped.store(false, std::memory_order_release);
}

TaskSystem::TaskSystem(TaskSystemDesc desc)
{
	mPools.PushBack(MakeUnique<TaskThreadPool>("ForegroundWorker", std::max(desc.NumForegroundWorkers, 1u)));
	mPools.PushBack(
		MakeUnique<TaskThreadPool>(
			"BackgroundWorker",
			std::max(desc.NumBackgroundWorkers, 1u),
			ThreadPriorityValue::Low));
	mPools.PushBack(
		MakeUnique<TaskThreadPool>(
			"PriorityWorker",
			std::max(desc.NumPriorityWorkers, 1u),
			ThreadPriorityValue::Highest,
			std::move(desc.OnPriorityWorkerStart)));
	Start();
}

TaskSystem::~TaskSystem()
{
	Stop();
}

void TaskSystem::Start()
{
	mbRunning = true;

	for (UniquePtr<TaskThreadPool>& pool : mPools)
	{
		pool->Start();
	}
}

void TaskSystem::Stop()
{
	for (UniquePtr<TaskThreadPool>& pool : mPools)
	{
		pool->Stop();
	}

	mbRunning = false;
}

TaskBatch* TaskSystem::EnqueueBatch(TaskBatch* batch)
{
	CR_ASSERT(!batch->mbDispatched.load(std::memory_order_acquire), "A task batch was enqueued twice");

	if (batch->pPool == nullptr)
	{
		batch->pPool = &GetPool(TaskThreadPoolName::Generic);
	}

	TaskBatch* next_batch = batch->pNextBatch;
	batch->mpEnqueuedNextBatch = next_batch;

	batch->mOnSignalled = [this, batch, next_batch]() {
		if (batch->HasCancelledTask())
		{
			if (next_batch != nullptr)
			{
				next_batch->SkipChain();
			}

			return;
		}

		if (batch->OnComplete)
		{
			batch->OnComplete();
		}

		if (next_batch != nullptr)
		{
			EnqueueBatch(next_batch);
		}
	};

	const uint32 count = static_cast<uint32>(batch->Executors.Size());
	batch->NumEnqueued = count;
	batch->Notifier.SetTargetValue(count);

	if (count == 0)
	{
		batch->mbDispatched.store(true, std::memory_order_release);
		batch->mOnSignalled();

		return batch;
	}

	batch->TaskRefs.Resize(count);
	uint64 touched_mask = 0;
	Array<Scheduler*> extra_touched;
	bool any_enqueued = false;

	for (size_t index = 0; index < count; ++index)
	{
		TaskThread* thread = batch->pPool->GetNextTaskThread();
		Scheduler& scheduler = thread->GetScheduler();
		batch->TaskRefs[index].pAssignedScheduler = &scheduler;
		const TaskID id = scheduler.EnqueueTaskExecutorDeferred(
			&batch->Executors[index],
			&batch->Notifier,
			&batch->mOnSignalled,
			false);
		batch->TaskRefs[index].Id = id;

		if (id.IsValid())
		{
			any_enqueued = true;
			const uint32 thread_index = thread->GetThreadIndex();

			if (thread_index < 64)
			{
				touched_mask |= uint64(1) << thread_index;
			}
			else if (!extra_touched.Contains(&scheduler))
			{
				extra_touched.PushBack(&scheduler);
			}
		}
	}

	batch->mbDispatched.store(true, std::memory_order_release);

	if (any_enqueued)
	{
		const uint32 pool_threads = batch->pPool->NumThreads();
		const uint32 mask_limit = std::min(pool_threads, 64u);

		for (uint32 thread_index = 0; thread_index < mask_limit; ++thread_index)
		{
			if ((touched_mask & (uint64(1) << thread_index)) != 0)
			{
				batch->pPool->GetThread(thread_index).GetScheduler().WakeAfterEnqueue();
			}
		}

		for (Scheduler* scheduler : extra_touched)
		{
			scheduler->WakeAfterEnqueue();
		}

		batch->pPool->WakePoolWaiters();
	}

	return batch;
}

Array<bool> TaskSystem::DequeueBatch(TaskBatch* batch)
{
	Array<bool> results;
	results.Resize(batch->TaskRefs.Size(), false);

	for (size_t index = 0; index < batch->TaskRefs.Size(); ++index)
	{
		results[index] = CancelTask(batch->TaskRefs[index]);
	}

	return results;
}

} // namespace CR

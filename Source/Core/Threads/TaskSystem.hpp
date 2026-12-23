// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Function.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Threads/Task.hpp>
#include <Core/Threads/TaskThread.hpp>

#include <algorithm>
#include <atomic>
#include <utility>

namespace CR {

enum class TaskThreadPoolName : uint32
{
	Generic,
	Background,
	Priority,
	Count
};

struct TaskSystemDesc
{
	uint32 NumForegroundWorkers = 3;
	uint32 NumBackgroundWorkers = 1;
	uint32 NumPriorityWorkers = 3;

	Function<void(uint32)> OnPriorityWorkerStart{};
};

class TaskBatch
{
public:
	TaskBatch() = default;
	TaskBatch(const TaskBatch&) = delete;
	TaskBatch& operator=(const TaskBatch&) = delete;

	~TaskBatch()
	{
		if (!IsCompleted()) [[unlikely]]
		{
			AssertFailed("IsCompleted()", __FILE__, __LINE__, "A task batch was destroyed before it completed");
		}
	}

	template <typename F>
	void AddTask(F&& function)
	{
		CR_ASSERT(!mbDispatched.load(std::memory_order_relaxed), "A task was added to a batch that is enqueued");
		Executors.EmplaceBack(Function<void()>(std::forward<F>(function)));
	}

	bool IsCompleted() const;
	bool HasCancelledTask() const;
	void AwaitCompletion();

	void ExecuteBlocking(bool execute_dependent_batches = false);

	void ResetState();

	TaskCompleteNotifier Notifier;
	uint32 NumEnqueued = 0;
	TaskThreadPool* pPool = nullptr;
	Array<TaskExecutorInstance<void>> Executors;
	Array<TaskRef> TaskRefs;

	TaskBatch* pNextBatch = nullptr;
	Function<void()> OnComplete;

private:
	friend class TaskSystem;

	Function<void()> mOnSignalled;

	void SkipChain();

	TaskBatch* mpEnqueuedNextBatch = nullptr;
	std::atomic<bool> mbDispatched = false;
	std::atomic<bool> mbSkipped = false;
};

class TaskSystem
{
public:
	explicit TaskSystem(TaskSystemDesc desc = {});
	~TaskSystem();

	TaskSystem(const TaskSystem&) = delete;
	TaskSystem& operator=(const TaskSystem&) = delete;

	void Start();

	void Stop();

	CR_FORCEINLINE bool IsRunning() const
	{
		return mbRunning;
	}

	CR_FORCEINLINE TaskThreadPool& GetPool(TaskThreadPoolName name)
	{
		return *mPools[static_cast<size_t>(name)];
	}

	template <typename F, typename R = std::invoke_result_t<std::decay_t<F>&>>
	Task<R> Enqueue(
		F&& function,
		TaskThreadPoolName pool = TaskThreadPoolName::Generic,
		TaskEnqueueFlags flags = TaskEnqueueFlags::None)
	{
		return GetPool(pool).Enqueue(std::forward<F>(function), flags);
	}

	TaskBatch* EnqueueBatch(TaskBatch* batch);

	Array<bool> DequeueBatch(TaskBatch* batch);

	CR_FORCEINLINE bool CancelTask(const TaskRef& task_ref)
	{
		if (!task_ref.IsValid())
		{
			return false;
		}

		return task_ref.pAssignedScheduler->Dequeue(task_ref.Id);
	}

	template <typename Body>
	void ParallelForEach(uint32 count, Body&& body, TaskThreadPoolName pool_name = TaskThreadPoolName::Generic);

	template <typename Body>
	void ParallelForEach_Batch(TaskBatch& batch, uint32 num_batches, uint32 count, Body&& body);

private:
	Array<UniquePtr<TaskThreadPool>> mPools;
	bool mbRunning = false;
};

template <typename Body>
void TaskSystem::ParallelForEach_Batch(TaskBatch& batch, uint32 num_batches, uint32 count, Body&& body)
{
	if (count == 0)
	{
		return;
	}

	num_batches = std::min(std::max(num_batches, 1u), count);
	const uint32 per_batch = count / num_batches;
	const uint32 remainder = count % num_batches;
	uint32 begin = 0;

	for (uint32 batch_index = 0; batch_index < num_batches; ++batch_index)
	{
		const uint32 end = begin + per_batch + (batch_index < remainder ? 1 : 0);

		batch.AddTask([body, begin, end, batch_index]() {
			for (uint32 index = begin; index < end; ++index)
			{
				body(index, batch_index);
			}
		});

		begin = end;
	}
}

template <typename Body>
void TaskSystem::ParallelForEach(uint32 count, Body&& body, TaskThreadPoolName pool_name)
{
	if (count == 0)
	{
		return;
	}

	TaskThreadPool& pool = GetPool(pool_name);
	const uint32 num_chunks = std::min(count, pool.NumThreads() + 1);
	const uint32 per_chunk = count / num_chunks;
	const uint32 remainder = count % num_chunks;
	const uint32 caller_end = per_chunk + (remainder > 0 ? 1 : 0);

	TaskBatch batch;
	batch.pPool = &pool;
	uint32 begin = caller_end;

	for (uint32 chunk = 1; chunk < num_chunks; ++chunk)
	{
		const uint32 end = begin + per_chunk + (chunk < remainder ? 1 : 0);

		batch.AddTask([&body, begin, end]() {
			for (uint32 index = begin; index < end; ++index)
			{
				body(index);
			}
		});

		begin = end;
	}

	EnqueueBatch(&batch);

	for (uint32 index = 0; index < caller_end; ++index)
	{
		body(index);
	}

	batch.AwaitCompletion();
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Threads/Scheduler.hpp>
#include <Core/Threads/Thread.hpp>

#include <atomic>
#include <utility>

namespace CR {

class TaskThreadPool;

class TaskThread : public Thread<Scheduler>
{
public:
	explicit TaskThread(const ThreadId& id, ThreadPriorityValue priority = ThreadPriorityValue::Normal);

	static TaskThread* Current();

	CR_FORCEINLINE TaskThreadPool* GetOwnerPool() const
	{
		return mpOwnerPool;
	}

	void SetOwnerPool(TaskThreadPool* pool);

	CR_FORCEINLINE uint32 GetThreadIndex() const
	{
		return mThreadIndex;
	}

	CR_FORCEINLINE void SetThreadIndex(uint32 index)
	{
		mThreadIndex = index;
	}

	bool IsFree() const;

	CR_FORCEINLINE uint32 NumTasks() const
	{
		return mScheduler.NumEnqueued();
	}

protected:
	void operator()() override;

private:
	TaskThreadPool* mpOwnerPool = nullptr;
	uint32 mThreadIndex = 0;
	std::atomic<bool> mbExecuting = false;
};

class TaskThreadPool
{
public:
	TaskThreadPool(
		StringView base_name,
		uint32 num_threads,
		ThreadPriorityValue priority = ThreadPriorityValue::Normal,
		Function<void(uint32)> on_thread_start = {});
	~TaskThreadPool();

	TaskThreadPool(const TaskThreadPool&) = delete;
	TaskThreadPool& operator=(const TaskThreadPool&) = delete;

	void Start();

	void Stop();

	CR_FORCEINLINE bool IsRunning() const
	{
		return mbRunning.load(std::memory_order_acquire);
	}

	CR_FORCEINLINE uint32 NumThreads() const
	{
		return static_cast<uint32>(mThreads.Size());
	}

	CR_FORCEINLINE TaskThread& GetThread(uint32 index)
	{
		return *mThreads[index];
	}

	TaskThread* GetNextTaskThread();

	bool TryStealTask(TaskThread* thief, ScheduledTask& out_task);

	template <typename F, typename R = std::invoke_result_t<std::decay_t<F>&>>
	Task<R> Enqueue(F&& function, TaskEnqueueFlags flags = TaskEnqueueFlags::None)
	{
		return GetNextTaskThread()->GetScheduler().Enqueue(std::forward<F>(function), flags);
	}

	bool HasQueuedWork() const;

	void WakeIdleWorker(const Scheduler* excluded);

	void WakePoolWaiters();

	void RunThreadStart(uint32 thread_index);

private:
	friend void RunTasksUntilSignalled(
		TaskCompleteNotifier& notifier,
		TaskThreadPool* pool,
		Span<const TaskRef> awaited);

	Array<UniquePtr<TaskThread>> mThreads;
	Function<void(uint32)> mOnThreadStart;
	std::atomic<bool> mbRunning = false;
	CacheLinePadded<std::atomic<uint32>> mCycle;
	CacheLinePadded<std::atomic<uint32>> mWakeEpoch;
	CacheLinePadded<std::atomic<uint32>> mNumPoolWaiters;
};

} // namespace CR

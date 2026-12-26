// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Function.hpp>
#include <Core/Macros.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Threads/Task.hpp>
#include <Core/Threads/ThreadId.hpp>

#include <atomic>
#include <type_traits>
#include <utility>

namespace CR {

enum class TaskEnqueueFlags : uint32
{
	None = 0x0,
	FireAndForget = 0x1
};

struct ScheduledTask
{
	TaskExecutorBase* pExecutor = nullptr;
	TaskCompleteNotifier* pNotifier = nullptr;
	Function<void()>* pOnSignalled = nullptr;
	bool bOwnsExecutor = false;

	void Execute();

	void Cancel();
};

class SchedulerBase
{
public:
	SchedulerBase() = default;
	SchedulerBase(const SchedulerBase&) = delete;
	SchedulerBase& operator=(const SchedulerBase&) = delete;
	virtual ~SchedulerBase() = default;

	CR_FORCEINLINE const ThreadId& GetOwnerThread() const
	{
		return mOwnerThread;
	}

	CR_FORCEINLINE void SetOwnerThread(const ThreadId& id)
	{
		mOwnerThread = id;
	}

	CR_FORCEINLINE TaskThreadPool* GetOwnerPool() const
	{
		return mpOwnerPool;
	}

	CR_FORCEINLINE void SetOwnerPool(TaskThreadPool* pool)
	{
		mpOwnerPool = pool;
	}

	template <typename F, typename R = std::invoke_result_t<std::decay_t<F>&>>
	Task<R> Enqueue(F&& function, TaskEnqueueFlags flags = TaskEnqueueFlags::None)
	{
		TaskExecutorInstance<R>* executor = new TaskExecutorInstance<R>(Function<R()>(std::forward<F>(function)));
		const bool fire_and_forget = flags == TaskEnqueueFlags::FireAndForget;
		EnqueueTaskExecutor(executor, &executor->GetNotifier(), nullptr, fire_and_forget);

		if (fire_and_forget)
		{
			return Task<R>();
		}

		return Task<R>(executor, true);
	}

	virtual TaskID EnqueueTaskExecutor(
		TaskExecutorBase* executor,
		TaskCompleteNotifier* notifier,
		Function<void()>* on_signalled,
		bool owns_executor) = 0;

	virtual bool Dequeue(TaskID id) = 0;

	virtual bool TakeOwnershipOfTask(TaskID id, TaskExecutorBase* executor) = 0;

	virtual bool HasWorkAssignedFromThread(const ThreadId& thread_id) const = 0;

	virtual uint32 NumEnqueued() const = 0;

	virtual void RequestStop() = 0;

private:
	ThreadId mOwnerThread;
	TaskThreadPool* mpOwnerPool = nullptr;
};

class Scheduler final : public SchedulerBase
{
public:
	~Scheduler() override;

	TaskID EnqueueTaskExecutor(
		TaskExecutorBase* executor,
		TaskCompleteNotifier* notifier,
		Function<void()>* on_signalled,
		bool owns_executor) override;

	TaskID EnqueueTaskExecutorDeferred(
		TaskExecutorBase* executor,
		TaskCompleteNotifier* notifier,
		Function<void()>* on_signalled,
		bool owns_executor);

	void WakeAfterEnqueue();

	bool Dequeue(TaskID id) override;

	bool TryTake(TaskID id, ScheduledTask& out_task);

	bool TakeOwnershipOfTask(TaskID id, TaskExecutorBase* executor) override;

	bool HasWorkAssignedFromThread(const ThreadId& thread_id) const override;

	uint32 NumEnqueued() const override;

	void RequestStop() override;

	bool TryWakeOwner();

	bool TryPop(ScheduledTask& out_task);

	bool TryStealFrom(ScheduledTask& out_task);

	void WaitForTasks(const std::atomic<bool>& stop_requested, uint32 timeout_ms = 0);

	void AcceptAll(Array<ScheduledTask>& out_tasks);

	void Flush();

	void CancelAll();

	void Reopen();

private:
	size_t FindQueued(TaskID id) const;

	mutable SpinLock mLock;
	Array<ScheduledTask> mQueue;
	size_t mHead = 0;
	uint32 mIdCounter = 0;
	bool mbStopped = false;
	std::atomic<uint32> mWakeCounter = 0;
	std::atomic<bool> mbOwnerWaiting = false;
	std::atomic<uint32> mNumEnqueued = 0;
};

} // namespace CR

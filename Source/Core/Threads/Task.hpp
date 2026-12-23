// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Function.hpp>
#include <Core/Macros.hpp>
#include <Core/Threads/ThreadId.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

#include <atomic>
#include <utility>

namespace CR {

class SchedulerBase;
class TaskThreadPool;

class TaskCompleteNotifier
{
public:
	TaskCompleteNotifier() = default;
	TaskCompleteNotifier(const TaskCompleteNotifier&) = delete;
	TaskCompleteNotifier& operator=(const TaskCompleteNotifier&) = delete;

	void SetTargetValue(uint32 num_tasks)
	{
		mRemaining.store(static_cast<int32>(num_tasks), std::memory_order_relaxed);
		mSignalled.store(num_tasks == 0 ? 1 : 0, std::memory_order_release);
	}

	void Reset()
	{
		SetTargetValue(0);
	}

	bool Release(int32 delta = 1, Function<void()>* on_signalled = nullptr)
	{
		if (mRemaining.fetch_sub(delta, std::memory_order_acq_rel) - delta > 0)
		{
			return false;
		}

		if (on_signalled != nullptr && *on_signalled)
		{
			(*on_signalled)();
		}

		mSignalled.store(1, std::memory_order_seq_cst);

		const bool has_pool_waiters = mNumPoolWaiters.load(std::memory_order_seq_cst) > 0;

		mSignalled.notify_all();

		return has_pool_waiters;
	}

	CR_FORCEINLINE void AddPoolWaiter()
	{
		mNumPoolWaiters.fetch_add(1, std::memory_order_seq_cst);
	}

	CR_FORCEINLINE void RemovePoolWaiter()
	{
		mNumPoolWaiters.fetch_sub(1, std::memory_order_seq_cst);
	}

	CR_FORCEINLINE bool IsInSignalState() const
	{
		return mSignalled.load(std::memory_order_seq_cst) != 0;
	}

	void WaitForSignal() const
	{
		while (!IsInSignalState())
		{
			mSignalled.wait(0, std::memory_order_acquire);
		}
	}

private:
	std::atomic<int32> mRemaining = 0;

	std::atomic<uint32> mSignalled = 1;
	std::atomic<uint32> mNumPoolWaiters = 0;
};

struct TaskID
{
	uint32 Value = 0;

	CR_FORCEINLINE bool IsValid() const
	{
		return Value != 0;
	}

	bool operator==(const TaskID&) const = default;
};

class TaskExecutorBase
{
public:
	TaskExecutorBase()
	{
		mNotifier.SetTargetValue(1);
	}

	TaskExecutorBase(const TaskExecutorBase&) = delete;
	TaskExecutorBase& operator=(const TaskExecutorBase&) = delete;

	TaskExecutorBase([[maybe_unused]] TaskExecutorBase&& other) noexcept : TaskExecutorBase()
	{
		CR_ASSERT(other.mpAssignedScheduler == nullptr, "An enqueued task executor was moved");
	}

	TaskExecutorBase& operator=(TaskExecutorBase&&) = delete;

	virtual ~TaskExecutorBase() = default;

	virtual void Execute() = 0;

	bool Complete(TaskCompleteNotifier* notifier, Function<void()>* on_signalled, bool cancelled);

	CR_FORCEINLINE TaskID GetTaskID() const
	{
		return mTaskId;
	}

	CR_FORCEINLINE void SetTaskID(TaskID id)
	{
		mTaskId = id;
	}

	CR_FORCEINLINE SchedulerBase* GetAssignedScheduler() const
	{
		return mpAssignedScheduler;
	}

	CR_FORCEINLINE void SetAssignedScheduler(SchedulerBase* scheduler)
	{
		mpAssignedScheduler = scheduler;
	}

	CR_FORCEINLINE const ThreadId& GetInitiatorThreadId() const
	{
		return mInitiatorThreadId;
	}

	CR_FORCEINLINE void SetInitiatorThreadId(const ThreadId& id)
	{
		mInitiatorThreadId = id;
	}

	CR_FORCEINLINE TaskCompleteNotifier& GetNotifier()
	{
		return mNotifier;
	}

	CR_FORCEINLINE bool IsCompleted() const
	{
		return mbCompleted.load(std::memory_order_acquire);
	}

	CR_FORCEINLINE bool IsCancelled() const
	{
		return mbCancelled.load(std::memory_order_acquire);
	}

private:
	TaskID mTaskId;
	ThreadId mInitiatorThreadId;

	SchedulerBase* mpAssignedScheduler = nullptr;
	TaskCompleteNotifier mNotifier;

	std::atomic<bool> mbCompleted = false;
	std::atomic<bool> mbCancelled = false;
};

template <typename R>
class TaskExecutorInstance final : public TaskExecutorBase
{
public:
	explicit TaskExecutorInstance(Function<R()> function) : mFunction(std::move(function)) {}

	TaskExecutorInstance(TaskExecutorInstance&& other) noexcept
		: TaskExecutorBase(std::move(other)), mFunction(std::move(other.mFunction))
	{
	}

	void Execute() override
	{
		mResult.Emplace(mFunction());
	}

	R& Result()
	{
		CR_ASSERT(mResult.HasValue(), "A cancelled task has no result");
		return mResult.Get();
	}

	R* TryResult()
	{
		return mResult.TryGet();
	}

private:
	Function<R()> mFunction;
	Optional<R> mResult;
};

template <>
class TaskExecutorInstance<void> final : public TaskExecutorBase
{
public:
	explicit TaskExecutorInstance(Function<void()> function) : mFunction(std::move(function)) {}

	TaskExecutorInstance(TaskExecutorInstance&& other) noexcept
		: TaskExecutorBase(std::move(other)), mFunction(std::move(other.mFunction))
	{
	}

	void Execute() override
	{
		mFunction();
	}

private:
	Function<void()> mFunction;
};

struct TaskRef
{
	TaskID Id;
	SchedulerBase* pAssignedScheduler = nullptr;

	CR_FORCEINLINE bool IsValid() const
	{
		return Id.IsValid() && pAssignedScheduler != nullptr;
	}
};

constexpr uint32 kMaxTaskHelpDepth = 8;

void RunTasksUntilSignalled(TaskCompleteNotifier& notifier, TaskThreadPool* pool, Span<const TaskRef> awaited);

void AssertNotDependentOnCurrentThread(const SchedulerBase* scheduler);

TaskThreadPool* GetOwnerPool(SchedulerBase* scheduler);

class TaskBase
{
public:
	TaskBase(const TaskBase&) = delete;
	TaskBase& operator=(const TaskBase&) = delete;

	CR_FORCEINLINE bool IsValid() const
	{
		return mpExecutor != nullptr;
	}

	CR_FORCEINLINE TaskID GetTaskID() const
	{
		return mpExecutor != nullptr ? mpExecutor->GetTaskID() : TaskID();
	}

	CR_FORCEINLINE SchedulerBase* GetAssignedScheduler() const
	{
		return mpExecutor != nullptr ? mpExecutor->GetAssignedScheduler() : nullptr;
	}

	CR_FORCEINLINE bool IsCompleted() const
	{
		return mpExecutor == nullptr || mpExecutor->IsCompleted();
	}

	CR_FORCEINLINE bool IsCancelled() const
	{
		return mpExecutor != nullptr && mpExecutor->IsCancelled();
	}

protected:
	TaskBase() = default;

	TaskBase(TaskExecutorBase* executor, bool owns_executor) : mpExecutor(executor), mbOwnsExecutor(owns_executor) {}

	TaskBase(TaskBase&& other) noexcept
		: mpExecutor(std::exchange(other.mpExecutor, nullptr)),
		  mbOwnsExecutor(std::exchange(other.mbOwnsExecutor, false))
	{
	}

	~TaskBase()
	{
		Release();
	}

	void MoveFrom(TaskBase& other)
	{
		Release();
		mpExecutor = std::exchange(other.mpExecutor, nullptr);
		mbOwnsExecutor = std::exchange(other.mbOwnsExecutor, false);
	}

	void Await_Internal();

private:
	void Release()
	{
		if (mpExecutor != nullptr && mbOwnsExecutor)
		{
			if (!mpExecutor->IsCompleted()) [[unlikely]]
			{
				AssertFailed("IsCompleted()", __FILE__, __LINE__, "An owned task was destroyed before it completed");
			}

			delete mpExecutor;
		}

		mpExecutor = nullptr;
	}

protected:
	TaskExecutorBase* mpExecutor = nullptr;
	bool mbOwnsExecutor = false;
};

template <typename R>
class Task final : public TaskBase
{
public:
	Task() = default;

	Task(TaskExecutorInstance<R>* executor, bool owns_executor) : TaskBase(executor, owns_executor) {}

	Task(Task&& other) noexcept : TaskBase(std::move(other)) {}

	Task& operator=(Task&& other) noexcept
	{
		MoveFrom(other);
		return *this;
	}

	R& Await()
	{
		Await_Internal();
		return static_cast<TaskExecutorInstance<R>*>(mpExecutor)->Result();
	}

	R* TryAwait()
	{
		Await_Internal();
		return static_cast<TaskExecutorInstance<R>*>(mpExecutor)->TryResult();
	}
};

template <>
class Task<void> final : public TaskBase
{
public:
	Task() = default;

	Task(TaskExecutorInstance<void>* executor, bool owns_executor) : TaskBase(executor, owns_executor) {}

	Task(Task&& other) noexcept : TaskBase(std::move(other)) {}

	Task& operator=(Task&& other) noexcept
	{
		MoveFrom(other);
		return *this;
	}

	void Await()
	{
		Await_Internal();
	}
};

template <typename R>
void AwaitAll(Span<Task<R>> tasks)
{
	for (Task<R>& task : tasks)
	{
		if (task.IsValid())
		{
			task.Await();
		}
	}
}

} // namespace CR

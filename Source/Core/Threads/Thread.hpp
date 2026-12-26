// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Macros.hpp>
#include <Core/Threads/Scheduler.hpp>
#include <Core/Threads/ThreadId.hpp>

#include <atomic>
#include <thread>

namespace CR {

void ThreadSleep(uint32 milliseconds);

uint32 GetHardwareThreadCount();

enum class ThreadPriorityValue : uint8
{
	Lowest,
	Low,
	Normal,
	High,
	Highest
};

void SetCurrentThreadPriority(ThreadPriorityValue priority);

class ThreadBase
{
public:
	ThreadBase(const ThreadBase&) = delete;
	ThreadBase& operator=(const ThreadBase&) = delete;
	virtual ~ThreadBase() = default;

	CR_FORCEINLINE const ThreadId& Id() const
	{
		return mId;
	}

	CR_FORCEINLINE ThreadPriorityValue GetPriority() const
	{
		return mPriority;
	}

	virtual SchedulerBase& GetScheduler() = 0;
	virtual bool IsRunning() const = 0;
	virtual void Stop() = 0;
	virtual void Join() = 0;
	virtual bool CanJoin() const = 0;

protected:
	ThreadBase(const ThreadId& id, ThreadPriorityValue priority) : mId(id), mPriority(priority) {}

	ThreadId mId;
	ThreadPriorityValue mPriority;
};

ThreadBase* CurrentThreadObject();

void SetCurrentThreadObject(ThreadBase* thread);

ThreadBase* GetThreadById(const ThreadId& id);

void RegisterThread(ThreadBase* thread);
void UnregisterThread(ThreadBase* thread);

template <typename TScheduler>
class Thread : public ThreadBase
{
public:
	~Thread() override
	{
		CR_ASSERT(!CanJoin(), "A thread was destroyed while still running");
	}

	TScheduler& GetScheduler() override
	{
		return mScheduler;
	}

	bool IsRunning() const override
	{
		return mbRunning.load(std::memory_order_acquire);
	}

	CR_FORCEINLINE bool IsStopping() const
	{
		return mbStopRequested.load(std::memory_order_acquire);
	}

	bool Start()
	{
		CR_ASSERT(!CanJoin(), "A thread was started twice");
		mbStopRequested.store(false, std::memory_order_release);
		mScheduler.SetOwnerThread(mId);
		mScheduler.Reopen();
		mbRunning.store(true, std::memory_order_release);
		RegisterThread(this);
		mThread = std::thread([this]() {
			SetCurrentThreadId(mId);
			SetCurrentThreadObject(this);
			SetCurrentThreadPriority(mPriority);
			(*this)();
			mScheduler.CancelAll();
			mbRunning.store(false, std::memory_order_release);
		});

		return true;
	}

	void Stop() override
	{
		mbStopRequested.store(true, std::memory_order_release);
		mScheduler.RequestStop();
	}

	void Join() override
	{
		if (mThread.joinable())
		{
			mThread.join();
			UnregisterThread(this);
		}
	}

	bool CanJoin() const override
	{
		return mThread.joinable();
	}

protected:
	explicit Thread(const ThreadId& id, ThreadPriorityValue priority = ThreadPriorityValue::Normal)
		: ThreadBase(id, priority)
	{
	}

	virtual void operator()() = 0;

	TScheduler mScheduler;
	std::atomic<bool> mbStopRequested = false;
	std::atomic<bool> mbRunning = false;

private:
	std::thread mThread;
};

} // namespace CR

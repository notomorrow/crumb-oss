// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/Thread.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>

#if CR_PLATFORM_WINDOWS
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <Windows.h>
#elif CR_PLATFORM_MACOS
#	include <pthread.h>
#	include <pthread/qos.h>
#endif

namespace CR {

namespace {

#if CR_PLATFORM_WINDOWS
int32 WindowsPriorityForPriority(ThreadPriorityValue priority)
{
	switch (priority)
	{
	case ThreadPriorityValue::Highest:
		return THREAD_PRIORITY_HIGHEST;
	case ThreadPriorityValue::High:
		return THREAD_PRIORITY_ABOVE_NORMAL;
	case ThreadPriorityValue::Normal:
		return THREAD_PRIORITY_NORMAL;
	case ThreadPriorityValue::Low:
		return THREAD_PRIORITY_BELOW_NORMAL;
	case ThreadPriorityValue::Lowest:
		return THREAD_PRIORITY_LOWEST;
	}

	return THREAD_PRIORITY_NORMAL;
}
#elif CR_PLATFORM_MACOS
qos_class_t QosClassForPriority(ThreadPriorityValue priority)
{
	switch (priority)
	{
	case ThreadPriorityValue::Highest:
	case ThreadPriorityValue::High:
		return QOS_CLASS_USER_INTERACTIVE;
	case ThreadPriorityValue::Normal:
		return QOS_CLASS_USER_INITIATED;
	case ThreadPriorityValue::Low:
		return QOS_CLASS_UTILITY;
	case ThreadPriorityValue::Lowest:
		return QOS_CLASS_BACKGROUND;
	}

	return QOS_CLASS_DEFAULT;
}
#endif

thread_local ThreadBase* tCurrentThreadObject = nullptr;

SpinLock gThreadRegistryLock;
HashMap<uint32, ThreadBase*> gThreadsById;

} // namespace

ThreadBase* CurrentThreadObject()
{
	return tCurrentThreadObject;
}

void SetCurrentThreadObject(ThreadBase* thread)
{
	tCurrentThreadObject = thread;
}

ThreadBase* GetThreadById(const ThreadId& id)
{
	SharedLock lock(gThreadRegistryLock);
	const auto thread = gThreadsById.Find(id.GetValue());

	return thread != gThreadsById.end() ? thread->Value : nullptr;
}

void RegisterThread(ThreadBase* thread)
{
	UniqueLock lock(gThreadRegistryLock);
	gThreadsById.Set(thread->Id().GetValue(), thread);
}

void UnregisterThread(ThreadBase* thread)
{
	UniqueLock lock(gThreadRegistryLock);
	const auto registered = gThreadsById.Find(thread->Id().GetValue());

	if (registered != gThreadsById.end() && registered->Value == thread)
	{
		gThreadsById.Erase(registered);
	}
}

void SetCurrentThreadPriority(ThreadPriorityValue priority)
{
#if CR_PLATFORM_WINDOWS
	(void)SetThreadPriority(GetCurrentThread(), WindowsPriorityForPriority(priority));
#elif CR_PLATFORM_MACOS
	(void)pthread_set_qos_class_self_np(QosClassForPriority(priority), 0);
#else
	(void)priority;
#endif
}

void ThreadSleep(uint32 milliseconds)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

uint32 GetHardwareThreadCount()
{
	const uint32 count = std::thread::hardware_concurrency();

	return count == 0 ? 4u : count;
}

} // namespace CR

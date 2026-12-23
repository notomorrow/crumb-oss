// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Threads/ThreadId.hpp>

#include <Core/IO/WidePath.hpp>
#include <Core/Utf8.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <thread>

#if CR_PLATFORM_WINDOWS
#	include <Windows.h>
#elif CR_PLATFORM_LINUX || CR_PLATFORM_MACOS
#	include <pthread.h>
#endif

namespace CR {

namespace {

constexpr uint32 kIndexShift = 4;
constexpr uint32 kMaxStaticThreadIds = 27;

#if CR_PLATFORM_LINUX
constexpr size_t kMaxThreadNameBytes = 15;
#else
constexpr size_t kMaxThreadNameBytes = 63;
#endif

thread_local ThreadId tCurrentThreadId;

uint32 AllocateStaticIndex()
{
	static std::atomic<uint32> sNextStaticIndex = 0;
	const uint32 index = sNextStaticIndex.fetch_add(1, std::memory_order_relaxed);
	CR_ASSERT(index < kMaxStaticThreadIds, "Too many static thread ids");

	return index;
}

uint32 AllocateDynamicIndex()
{
	static std::atomic<uint32> sNextDynamicIndex = 1;
	const uint32 index = sNextDynamicIndex.fetch_add(1, std::memory_order_relaxed);

	return index & (ThreadId::kIndexMask >> kIndexShift);
}

void SetPlatformThreadName(StringView name)
{
	char narrow_name[64] = {};
	const StringView cut_name = TruncateUtf8(name, kMaxThreadNameBytes);
	const size_t length = cut_name.Size();

	for (size_t index = 0; index < length; ++index)
	{
		narrow_name[index] = cut_name[index];
	}

#if CR_PLATFORM_WINDOWS
	const Result<Array<wchar_t>> wide_name = Utf8ToWide(StringView(narrow_name, length));

	if (wide_name)
	{
		SetThreadDescription(GetCurrentThread(), wide_name->Data());
	}
#elif CR_PLATFORM_LINUX
	pthread_setname_np(pthread_self(), narrow_name);
#elif CR_PLATFORM_MACOS
	pthread_setname_np(narrow_name);
#endif
}

} // namespace

const StaticThreadId gTIDMain("Main");

ThreadId::ThreadId(StringView name, ThreadCategory category)
	: mValue(kDynamicMask | (AllocateDynamicIndex() << kIndexShift) | static_cast<uint32>(category))
{
	CopyName(name);
}

const ThreadId& ThreadId::Current()
{
	return tCurrentThreadId;
}

StaticThreadId::StaticThreadId(StringView name) : ThreadId((1u << AllocateStaticIndex()) << kIndexShift, name) {}

uint32 StaticThreadId::GetStaticThreadIndex() const
{
	return static_cast<uint32>(std::countr_zero(mValue >> kIndexShift));
}

void SetCurrentThreadId(const ThreadId& id)
{
	tCurrentThreadId = id;

	if (id.IsValid())
	{
		SetPlatformThreadName(id.GetName());
	}
}

uint32 NumCores()
{
	return std::max(1u, std::thread::hardware_concurrency());
}

} // namespace CR

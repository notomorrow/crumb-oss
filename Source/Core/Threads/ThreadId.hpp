// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <algorithm>

namespace CR {

using ThreadMask = uint32;

enum class ThreadCategory : ThreadMask
{
	None = 0x0,
	Task = 0x1
};

class ThreadId
{
public:
	static constexpr ThreadMask kCategoryMask = 0xfu;
	static constexpr ThreadMask kIndexMask = 0x7ffffff0u;
	static constexpr ThreadMask kDynamicMask = 0x80000000u;
	static constexpr size_t kMaxNameBytes = 63;

	ThreadId() = default;

	ThreadId(StringView name, ThreadCategory category);

	static const ThreadId& Current();

	static ThreadId Invalid()
	{
		return ThreadId();
	}

	CR_FORCEINLINE StringView GetName() const
	{
		return StringView(mName, mNameSize);
	}

	CR_FORCEINLINE ThreadCategory GetCategory() const
	{
		return static_cast<ThreadCategory>(mValue & kCategoryMask);
	}

	CR_FORCEINLINE bool IsDynamic() const
	{
		return (mValue & kDynamicMask) != 0;
	}

	CR_FORCEINLINE bool IsStatic() const
	{
		return IsValid() && !IsDynamic();
	}

	CR_FORCEINLINE uint32 GetValue() const
	{
		return mValue;
	}

	CR_FORCEINLINE ThreadMask GetMask() const
	{
		if (IsDynamic())
		{
			return mValue & (kCategoryMask | kDynamicMask);
		}

		return mValue;
	}

	CR_FORCEINLINE bool IsValid() const
	{
		return mValue != 0;
	}

	bool operator==(const ThreadId& other) const
	{
		return mValue == other.mValue;
	}

protected:
	ThreadId(uint32 value, StringView name) : mValue(value)
	{
		CopyName(name);
	}

	void CopyName(StringView name)
	{
		const size_t length = std::min(name.Size(), kMaxNameBytes);

		for (size_t index = 0; index < length; ++index)
		{
			mName[index] = name[index];
		}

		mName[length] = '\0';
		mNameSize = static_cast<uint8>(length);
	}

	uint32 mValue = 0;
	char mName[kMaxNameBytes + 1] = {};
	uint8 mNameSize = 0;
};

class StaticThreadId : public ThreadId
{
public:
	explicit StaticThreadId(StringView name);

	uint32 GetStaticThreadIndex() const;

	CR_FORCEINLINE explicit operator ThreadMask() const
	{
		return mValue;
	}
};

CR_FORCEINLINE ThreadMask operator|(const StaticThreadId& left, const StaticThreadId& right)
{
	return left.GetValue() | right.GetValue();
}

CR_FORCEINLINE ThreadMask operator|(ThreadMask left, const StaticThreadId& right)
{
	return left | right.GetValue();
}

CR_FORCEINLINE ThreadMask operator|(const StaticThreadId& left, ThreadCategory right)
{
	return left.GetValue() | static_cast<ThreadMask>(right);
}

extern const StaticThreadId gTIDMain;

CR_FORCEINLINE const ThreadId& CurrentThreadId()
{
	return ThreadId::Current();
}

void SetCurrentThreadId(const ThreadId& id);

CR_FORCEINLINE bool IsThreadInMask(const ThreadId& id, ThreadMask mask)
{
	return (id.GetMask() & mask & ~ThreadId::kDynamicMask) != 0;
}

CR_FORCEINLINE bool IsOnThread(ThreadMask mask)
{
	return IsThreadInMask(CurrentThreadId(), mask);
}

CR_FORCEINLINE bool IsOnThread(const StaticThreadId& id)
{
	return IsOnThread(static_cast<ThreadMask>(id));
}

CR_FORCEINLINE bool IsOnThread(ThreadCategory category)
{
	return IsOnThread(static_cast<ThreadMask>(category));
}

uint32 NumCores();

} // namespace CR

#define CR_ASSERT_ON_THREAD(mask, ...) CR_ASSERT(::CR::IsOnThread(mask), "" __VA_ARGS__)

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Function.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <atomic>
#include <type_traits>

namespace CR {

inline constexpr uint32 kAtomicWaitForever = 0xffffffffu;

template <typename T>
void AtomicStoreMax(std::atomic<T>& target, T value, std::memory_order order = std::memory_order_relaxed)
{
	T current = target.load(std::memory_order_relaxed);

	while (value > current && !target.compare_exchange_weak(current, value, order, std::memory_order_relaxed))
	{
		continue;
	}
}

template <typename T>
bool AtomicDecrementIfNonZero(std::atomic<T>& target, std::memory_order order = std::memory_order_relaxed)
{
	T current = target.load(std::memory_order_relaxed);

	while (current > 0)
	{
		if (target.compare_exchange_weak(current, current - 1, order, std::memory_order_relaxed))
		{
			return true;
		}
	}

	return false;
}

bool AtomicWaitFor(std::atomic<uint32>& value, uint32 expected, uint32 timeout_ms);

bool AtomicWaitUntil(std::atomic<uint32>& value, uint32 expected, uint32 timeout_ms, FunctionRef<bool()> done);

void AtomicNotifyOne(std::atomic<uint32>& value);

void AtomicNotifyAll(std::atomic<uint32>& value);

template <typename T>
class AtomicBitFlags
{
	static_assert(std::is_enum_v<T>, "AtomicBitFlags holds an enum");

	using UnderlyingType = std::underlying_type_t<T>;

public:
	AtomicBitFlags() = delete;

	CR_FORCEINLINE explicit AtomicBitFlags(T value) : mValue(static_cast<UnderlyingType>(value)) {}

	AtomicBitFlags& operator=(T value)
	{
		mValue.store(static_cast<UnderlyingType>(value), std::memory_order_release);
		return *this;
	}

	CR_FORCEINLINE AtomicBitFlags& operator|=(T flags)
	{
		mValue.fetch_or(static_cast<UnderlyingType>(flags), std::memory_order_release);
		return *this;
	}

	CR_FORCEINLINE AtomicBitFlags& operator&=(T flags)
	{
		mValue.fetch_and(static_cast<UnderlyingType>(flags), std::memory_order_release);
		return *this;
	}

	CR_FORCEINLINE T operator&(T flags) const
	{
		return static_cast<T>(static_cast<UnderlyingType>(Get()) & static_cast<UnderlyingType>(flags));
	}

	CR_FORCEINLINE T Get() const
	{
		return static_cast<T>(mValue.load(std::memory_order_acquire));
	}

private:
	std::atomic<UnderlyingType> mValue;
};

} // namespace CR

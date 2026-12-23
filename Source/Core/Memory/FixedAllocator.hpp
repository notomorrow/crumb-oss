// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Bits.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>

namespace CR {

template <typename T, size_t N, size_t Alignment>
class FixedAllocation
{
public:
	FixedAllocation() = default;
	FixedAllocation(const FixedAllocation&) = delete;
	FixedAllocation& operator=(const FixedAllocation&) = delete;

	CR_FORCEINLINE T* GetBuffer()
	{
		return reinterpret_cast<T*>(mInline);
	}

	CR_FORCEINLINE const T* GetBuffer() const
	{
		return reinterpret_cast<const T*>(mInline);
	}

	CR_FORCEINLINE size_t GetCapacity() const
	{
		return N;
	}

	CR_FORCEINLINE bool IsInline() const
	{
		return true;
	}

	template <typename A>
	void Allocate(A&, size_t count)
	{
		CR_ASSERT(count <= N, "Fixed storage asked for more than it holds");
	}

	template <typename A>
	void Free(A&)
	{
	}

private:
	alignas(std::max(alignof(T), Alignment)) std::byte mInline[N * sizeof(T)];
};

template <size_t N, size_t Alignment = 1>
class FixedAllocator
{
public:
	static_assert(N > 0, "FixedAllocator needs room for at least one element");
	static_assert(IsPowerOfTwo(Alignment), "A FixedAllocator's alignment must be a power of two");

	static constexpr size_t kFixedCapacity = N;

	template <typename T>
	using Allocation = FixedAllocation<T, N, Alignment>;

	void* Allocate(size_t, size_t)
	{
		CR_ASSERT(false, "FixedAllocator has no heap to allocate from");

		return nullptr;
	}

	void Free(void* pointer)
	{
		CR_ASSERT(pointer == nullptr, "FixedAllocator has no heap to free to");
	}
};

template <typename A>
concept IsFixedAllocator = requires {
	{ A::kFixedCapacity } -> std::convertible_to<size_t>;
};

} // namespace CR

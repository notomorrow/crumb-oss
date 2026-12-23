// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Memory/DynamicAllocator.hpp>

#include <concepts>
#include <type_traits>

namespace CR {

template <typename T, size_t N, typename FallbackAllocator>
class InlineAllocation
{
public:
	InlineAllocation() = default;
	InlineAllocation(const InlineAllocation&) = delete;
	InlineAllocation& operator=(const InlineAllocation&) = delete;

	InlineAllocation(InlineAllocation&& other) noexcept : mHeap(std::move(other.mHeap)) {}

	InlineAllocation& operator=(InlineAllocation&& other) noexcept
	{
		mHeap = std::move(other.mHeap);

		return *this;
	}

	CR_FORCEINLINE T* GetBuffer()
	{
		return IsInline() ? reinterpret_cast<T*>(mInline) : mHeap.GetBuffer();
	}

	CR_FORCEINLINE const T* GetBuffer() const
	{
		return IsInline() ? reinterpret_cast<const T*>(mInline) : mHeap.GetBuffer();
	}

	CR_FORCEINLINE size_t GetCapacity() const
	{
		return IsInline() ? N : mHeap.GetCapacity();
	}

	CR_FORCEINLINE bool IsInline() const
	{
		return mHeap.GetBuffer() == nullptr;
	}

	template <typename A>
	void Allocate(A&, size_t count)
	{
		CR_ASSERT(IsInline(), "Allocate called on storage that is already allocated");

		if (count > N)
		{
			FallbackAllocator fallback;
			mHeap.Allocate(fallback, count);
		}
	}

	template <typename A>
	void Free(A&)
	{
		FallbackAllocator fallback;
		mHeap.Free(fallback);
	}

	void TakeOwnership(T* buffer, size_t capacity)
	{
		mHeap.TakeOwnership(buffer, capacity);
	}

	[[nodiscard]] T* Release()
	{
		return mHeap.Release();
	}

private:
	alignas(T) std::byte mInline[N * sizeof(T)];
	DynamicAllocation<T> mHeap;
};

template <size_t N, typename FallbackAllocator = DynamicAllocator>
	requires IsRawAllocator<FallbackAllocator> &&
	         std::is_empty_v<FallbackAllocator> &&
	         std::default_initializable<FallbackAllocator>
class InlineAllocator
{
public:
	static_assert(N > 0, "InlineAllocator needs room for at least one element");

	template <typename T>
	using Allocation = InlineAllocation<T, N, FallbackAllocator>;

	CR_FORCEINLINE void* Allocate(size_t size, size_t alignment)
	{
		FallbackAllocator fallback;

		return fallback.Allocate(size, alignment);
	}

	CR_FORCEINLINE void Free(void* pointer)
	{
		FallbackAllocator fallback;
		fallback.Free(pointer);
	}
};

} // namespace CR

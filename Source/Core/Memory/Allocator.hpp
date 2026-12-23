// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Bits.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <concepts>
#include <limits>
#include <new>
#include <type_traits>
#include <utility>

namespace CR {

template <typename A>
concept IsRawAllocator = requires(A& allocator, void* pointer, size_t size, size_t alignment) {
	{ allocator.Allocate(size, alignment) } -> std::same_as<void*>;
	{ allocator.Free(pointer) } -> std::same_as<void>;
};

template <typename S, typename T, typename A>
concept IsAllocationStorage = std::default_initializable<S> &&
                              requires(S& storage, const S& const_storage, A& allocator, size_t count) {
								  { storage.GetBuffer() } -> std::same_as<T*>;
								  { const_storage.GetBuffer() } -> std::same_as<const T*>;
								  { const_storage.GetCapacity() } -> std::same_as<size_t>;
								  { const_storage.IsInline() } -> std::same_as<bool>;
								  { storage.Allocate(allocator, count) } -> std::same_as<void>;
								  { storage.Free(allocator) } -> std::same_as<void>;
							  };

struct alignas(64) AllocatorProbeOveraligned
{
	std::byte Bytes[64];
};

template <typename A>
concept IsStatelessAllocator = IsRawAllocator<A> && std::is_empty_v<A> && std::default_initializable<A>;

template <typename A>
concept IsContainerAllocator = IsStatelessAllocator<A> &&
                               IsAllocationStorage<typename A::template Allocation<std::byte>, std::byte, A> &&
                               IsAllocationStorage<
								   typename A::template Allocation<AllocatorProbeOveraligned>,
								   AllocatorProbeOveraligned,
								   A>;

template <typename T>
class DynamicAllocation
{
public:
	DynamicAllocation() = default;
	DynamicAllocation(const DynamicAllocation&) = delete;
	DynamicAllocation& operator=(const DynamicAllocation&) = delete;

	DynamicAllocation(DynamicAllocation&& other) noexcept
		: mpBuffer(std::exchange(other.mpBuffer, nullptr)), mCapacity(std::exchange(other.mCapacity, 0))
	{
	}

	DynamicAllocation& operator=(DynamicAllocation&& other) noexcept
	{
		CR_ASSERT(mpBuffer == nullptr, "Free a DynamicAllocation before moving another into it");

		mpBuffer = std::exchange(other.mpBuffer, nullptr);
		mCapacity = std::exchange(other.mCapacity, 0);

		return *this;
	}

	~DynamicAllocation()
	{
		CR_ASSERT(mpBuffer == nullptr, "DynamicAllocation destroyed without being freed");
	}

	CR_FORCEINLINE T* GetBuffer()
	{
		return mpBuffer;
	}

	CR_FORCEINLINE const T* GetBuffer() const
	{
		return mpBuffer;
	}

	CR_FORCEINLINE size_t GetCapacity() const
	{
		return mCapacity;
	}

	CR_FORCEINLINE bool IsInline() const
	{
		return false;
	}

	template <IsRawAllocator A>
	void Allocate(A& allocator, size_t count)
	{
		CR_ASSERT(mpBuffer == nullptr, "Allocate called on storage that is already allocated");

		if (count == 0)
		{
			return;
		}

		CR_ASSERT(count <= std::numeric_limits<size_t>::max() / sizeof(T), "Allocation size overflows");
		mpBuffer = static_cast<T*>(allocator.Allocate(count * sizeof(T), alignof(T)));
		CR_ASSERT(mpBuffer != nullptr, "Allocator returned no memory");

		mCapacity = count;
	}

	template <IsRawAllocator A>
	void Free(A& allocator)
	{
		if (mpBuffer != nullptr)
		{
			allocator.Free(mpBuffer);
		}

		mpBuffer = nullptr;
		mCapacity = 0;
	}

	void TakeOwnership(T* buffer, size_t capacity)
	{
		CR_ASSERT(mpBuffer == nullptr, "TakeOwnership called on storage that is already allocated");

		mpBuffer = buffer;
		mCapacity = capacity;
	}

	[[nodiscard]] T* Release()
	{
		mCapacity = 0;

		return std::exchange(mpBuffer, nullptr);
	}

private:
	T* mpBuffer = nullptr;
	size_t mCapacity = 0;
};

template <typename T, IsRawAllocator A, typename... Args>
T* New(A& allocator, Args&&... args)
{
	void* memory = allocator.Allocate(sizeof(T), alignof(T));
	CR_ASSERT(memory != nullptr, "Allocator returned no memory");

	return ::new (memory) T(std::forward<Args>(args)...);
}

template <typename T, IsRawAllocator A>
void Delete(A& allocator, T* object)
{
	if (object == nullptr)
	{
		return;
	}

	object->~T();
	allocator.Free(object);
}

template <typename T, IsStatelessAllocator A>
struct StdAllocatorAdapter
{
	using value_type = T;

	StdAllocatorAdapter() = default;

	template <typename U>
	StdAllocatorAdapter(const StdAllocatorAdapter<U, A>&)
	{
	}

	T* allocate(size_t count)
	{
		A allocator;
		void* memory = allocator.Allocate(count * sizeof(T), alignof(T));
		CR_ASSERT(memory != nullptr, "Allocator returned no memory");

		return static_cast<T*>(memory);
	}

	void deallocate(T* pointer, [[maybe_unused]] size_t count)
	{
		A allocator;
		allocator.Free(pointer);
	}

	template <typename U>
	bool operator==(const StdAllocatorAdapter<U, A>&) const
	{
		return true;
	}
};

} // namespace CR

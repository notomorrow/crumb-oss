// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/Allocator.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/Upcast.hpp>

#include <compare>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace CR {

template <typename T, IsStatelessAllocator A = DynamicAllocator>
struct AllocatorDelete
{
	AllocatorDelete() = default;

	template <typename U>
		requires std::is_convertible_v<U*, T*>
	AllocatorDelete(const AllocatorDelete<U, A>&)
	{
	}

	void operator()(T* object) const
	{
		A allocator;
		Delete(allocator, object);
	}
};

template <typename U, typename T>
concept IsUniquePtrConvertible = !std::is_same_v<U, T> &&
                                 std::is_convertible_v<U*, T*> &&
                                 (std::has_virtual_destructor_v<T> || std::is_trivially_destructible_v<U>);

template <typename T, IsStatelessAllocator A = DynamicAllocator>
class UniquePtr
{
	using StdType = std::unique_ptr<T, AllocatorDelete<T, A>>;

public:
	UniquePtr() = default;

	UniquePtr(std::nullptr_t) {}

	template <typename U>
		requires(std::is_same_v<U, T> || IsUniquePtrConvertible<U, T>)
	explicit UniquePtr(U* object) : mPointer(UpcastObject<T>(object))
	{
	}

	template <IsUniquePtrConvertible<T> U>
	UniquePtr(UniquePtr<U, A>&& other) noexcept : mPointer(UpcastObject<T>(other.Release()))
	{
	}

	template <IsUniquePtrConvertible<T> U>
	UniquePtr& operator=(UniquePtr<U, A>&& other) noexcept
	{
		mPointer.reset(UpcastObject<T>(other.Release()));
		return *this;
	}

	UniquePtr(UniquePtr&&) noexcept = default;
	UniquePtr& operator=(UniquePtr&&) noexcept = default;

	CR_FORCEINLINE T* Get() const
	{
		return mPointer.get();
	}

	CR_FORCEINLINE T* operator->() const
	{
		CR_ASSERT(mPointer != nullptr, "Dereferencing an empty UniquePtr");
		return mPointer.get();
	}

	CR_FORCEINLINE T& operator*() const
	{
		CR_ASSERT(mPointer != nullptr, "Dereferencing an empty UniquePtr");
		return *mPointer;
	}

	CR_FORCEINLINE explicit operator bool() const
	{
		return mPointer != nullptr;
	}

	CR_FORCEINLINE bool operator!() const
	{
		return mPointer == nullptr;
	}

	CR_FORCEINLINE bool operator==(const UniquePtr& other) const
	{
		return mPointer == other.mPointer;
	}

	CR_FORCEINLINE bool operator==(std::nullptr_t) const
	{
		return mPointer == nullptr;
	}

	CR_FORCEINLINE auto operator<=>(const UniquePtr& other) const
	{
		return std::compare_three_way{}(mPointer.get(), other.mPointer.get());
	}

	CR_FORCEINLINE void Reset(std::nullptr_t = nullptr)
	{
		mPointer.reset();
	}

	template <typename U>
		requires(std::is_same_v<U, T> || IsUniquePtrConvertible<U, T>)
	void Reset(U* object)
	{
		mPointer.reset(UpcastObject<T>(object));
	}

	template <typename... Args>
	UniquePtr& Emplace(Args&&... args)
	{
		A allocator;
		mPointer.reset(New<T>(allocator, std::forward<Args>(args)...));

		return *this;
	}

	[[nodiscard]] CR_FORCEINLINE T* Release()
	{
		return mPointer.release();
	}

private:
	StdType mPointer;
};

template <>
class UniquePtr<void>
{
public:
	using DestroyFunction = void (*)(void* object);

	UniquePtr() = default;

	UniquePtr(std::nullptr_t) {}

	template <typename T, IsStatelessAllocator A>
	UniquePtr(UniquePtr<T, A>&& other) noexcept : mpObject(other.Release()), mpDestroy(&DestroyAs<T, A>)
	{
	}

	UniquePtr(UniquePtr&& other) noexcept
		: mpObject(std::exchange(other.mpObject, nullptr)), mpDestroy(std::exchange(other.mpDestroy, nullptr))
	{
	}

	UniquePtr& operator=(UniquePtr&& other) noexcept
	{
		if (this != &other)
		{
			Reset();
			mpObject = std::exchange(other.mpObject, nullptr);
			mpDestroy = std::exchange(other.mpDestroy, nullptr);
		}

		return *this;
	}

	UniquePtr(const UniquePtr&) = delete;
	UniquePtr& operator=(const UniquePtr&) = delete;

	~UniquePtr()
	{
		Reset();
	}

	CR_FORCEINLINE void* Get() const
	{
		return mpObject;
	}

	CR_FORCEINLINE explicit operator bool() const
	{
		return mpObject != nullptr;
	}

	CR_FORCEINLINE bool operator!() const
	{
		return mpObject == nullptr;
	}

	CR_FORCEINLINE bool operator==(std::nullptr_t) const
	{
		return mpObject == nullptr;
	}

	void Reset()
	{
		if (mpObject != nullptr)
		{
			mpDestroy(mpObject);
		}

		mpObject = nullptr;
		mpDestroy = nullptr;
	}

private:
	template <typename T, IsStatelessAllocator A>
	static void DestroyAs(void* object)
	{
		AllocatorDelete<T, A>()(static_cast<T*>(object));
	}

	void* mpObject = nullptr;
	DestroyFunction mpDestroy = nullptr;
};

template <typename T, IsStatelessAllocator A = DynamicAllocator, typename... Args>
[[nodiscard]] UniquePtr<T, A> MakeUnique(Args&&... args)
{
	A allocator;
	return UniquePtr<T, A>(New<T>(allocator, std::forward<Args>(args)...));
}

} // namespace CR

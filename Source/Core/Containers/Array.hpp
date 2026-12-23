// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Containers/Algorithms.hpp>
#include <Core/Containers/IteratorSentinel.hpp>
#include <Core/FunctionWrapper.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/FixedAllocator.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Types.hpp>
#include <Core/TypeTraits.hpp>

#include <algorithm>
#include <compare>
#include <initializer_list>
#include <iterator>
#include <type_traits>
#include <utility>

namespace CR {

#if CR_ASSERTS

/// An array iterator that asserts when it is used after its array changed in a way that can move elements.
template <typename T>
class ArrayCheckedIterator
{
public:
	using iterator_category = std::random_access_iterator_tag;
	using value_type = std::remove_cv_t<T>;
	using difference_type = std::ptrdiff_t;
	using pointer = T*;
	using reference = T&;

	ArrayCheckedIterator() = default;

	ArrayCheckedIterator(T* element, T* begin, T* end, const uint32* sentinel)
		: mpElement(element), mpBegin(begin), mpEnd(end), mpSentinel(sentinel), mSentinelVersion(*sentinel)
	{
	}

	template <typename U>
		requires std::is_same_v<const U, T>
	ArrayCheckedIterator(const ArrayCheckedIterator<U>& other)
		: mpElement(other.mpElement), mpBegin(other.mpBegin), mpEnd(other.mpEnd), mpSentinel(other.mpSentinel),
		  mSentinelVersion(other.mSentinelVersion)
	{
	}

	T& operator*() const
	{
		CheckDereference(mpElement);
		return *mpElement;
	}

	T* operator->() const
	{
		CheckDereference(mpElement);
		return mpElement;
	}

	T& operator[](difference_type offset) const
	{
		CheckDereference(mpElement + offset);
		return mpElement[offset];
	}

	ArrayCheckedIterator& operator++()
	{
		++mpElement;
		return *this;
	}

	ArrayCheckedIterator operator++(int)
	{
		ArrayCheckedIterator previous = *this;
		++mpElement;

		return previous;
	}

	ArrayCheckedIterator& operator--()
	{
		--mpElement;
		return *this;
	}

	ArrayCheckedIterator operator--(int)
	{
		ArrayCheckedIterator previous = *this;
		--mpElement;

		return previous;
	}

	ArrayCheckedIterator& operator+=(difference_type offset)
	{
		mpElement += offset;
		return *this;
	}

	ArrayCheckedIterator& operator-=(difference_type offset)
	{
		mpElement -= offset;
		return *this;
	}

	friend ArrayCheckedIterator operator+(ArrayCheckedIterator it, difference_type offset)
	{
		it += offset;
		return it;
	}

	friend ArrayCheckedIterator operator+(difference_type offset, ArrayCheckedIterator it)
	{
		it += offset;
		return it;
	}

	friend ArrayCheckedIterator operator-(ArrayCheckedIterator it, difference_type offset)
	{
		it -= offset;
		return it;
	}

	friend difference_type operator-(const ArrayCheckedIterator& left, const ArrayCheckedIterator& right)
	{
		return left.mpElement - right.mpElement;
	}

	friend bool operator==(const ArrayCheckedIterator& left, const ArrayCheckedIterator& right)
	{
		return left.mpElement == right.mpElement;
	}

	friend std::strong_ordering operator<=>(const ArrayCheckedIterator& left, const ArrayCheckedIterator& right)
	{
		return left.mpElement <=> right.mpElement;
	}

	/// Returns true when the array has changed since this iterator was made, so dereferencing it would assert.
	bool IsStale() const
	{
		return mpSentinel != nullptr && *mpSentinel != mSentinelVersion;
	}

private:
	template <typename U>
	friend class ArrayCheckedIterator;

	void CheckDereference(const T* element) const
	{
		CR_ASSERT(mpSentinel != nullptr, "Dereferencing an iterator that belongs to no array");
		CR_ASSERT(*mpSentinel == mSentinelVersion, "Array iterator used after the array changed");
		CR_ASSERT(element >= mpBegin && element < mpEnd, "Array iterator out of range");
	}

	T* mpElement = nullptr;
	T* mpBegin = nullptr;
	T* mpEnd = nullptr;
	const uint32* mpSentinel = nullptr;
	uint32 mSentinelVersion = 0;
};

template <typename T>
using ArrayIterator = ArrayCheckedIterator<T>;

#else

template <typename T>
using ArrayIterator = T*;

#endif

/// A growable array allowing for custom allocators, including inline / stack allocation
template <typename T, IsContainerAllocator A = DynamicAllocator>
class Array
{
public:
	using Iterator = ArrayIterator<T>;
	using ConstIterator = ArrayIterator<const T>;

	Array() = default;

	Array(std::initializer_list<T> items)
	{
		AppendCopies(items.begin(), items.size());
	}

	/// Makes an array of count value-initialized elements.
	explicit Array(size_t count)
	{
		Resize(count);
	}

	Array(size_t count, const T& value)
	{
		Resize(count, value);
	}

	Array(const T* items, size_t count)
	{
		AppendCopies(items, count);
	}

	Array(const Array& other) : mAllocator(other.mAllocator)
	{
		AppendCopies(other.Data(), other.Size());
	}

	Array(Array&& other) noexcept : mAllocator(other.mAllocator)
	{
		TakeElements(other);
	}

	Array& operator=(const Array& other)
	{
		if (this == &other)
		{
			return *this;
		}

		Clear();
		AppendCopies(other.Data(), other.Size());

		return *this;
	}

	Array& operator=(Array&& other) noexcept
	{
		if (this == &other)
		{
			return *this;
		}

		DestroyElements(0, mSize);
		mSize = 0;
		mStorage.Free(mAllocator);
		TakeElements(other);

		return *this;
	}

	Array& operator=(std::initializer_list<T> items)
	{
		Clear();
		AppendCopies(items.begin(), items.size());

		return *this;
	}

	~Array()
	{
		DestroyElements(0, mSize);
		mStorage.Free(mAllocator);
	}

	CR_FORCEINLINE size_t Size() const
	{
		return mSize;
	}

	CR_FORCEINLINE size_t Capacity() const
	{
		return mStorage.GetCapacity();
	}

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mSize == 0;
	}

	CR_FORCEINLINE bool Any() const
	{
		return mSize != 0;
	}

	CR_FORCEINLINE T* Data()
	{
		return mStorage.GetBuffer();
	}

	CR_FORCEINLINE const T* Data() const
	{
		return mStorage.GetBuffer();
	}

	CR_FORCEINLINE T& operator[](size_t index)
	{
		CR_ASSERT(index < mSize, "Array index out of range");
		return Data()[index];
	}

	CR_FORCEINLINE const T& operator[](size_t index) const
	{
		CR_ASSERT(index < mSize, "Array index out of range");
		return Data()[index];
	}

	CR_FORCEINLINE T& Front()
	{
		return (*this)[0];
	}

	CR_FORCEINLINE const T& Front() const
	{
		return (*this)[0];
	}

	CR_FORCEINLINE T& Back()
	{
		CR_ASSERT(mSize > 0, "Back of an empty array");
		return Data()[mSize - 1];
	}

	CR_FORCEINLINE const T& Back() const
	{
		CR_ASSERT(mSize > 0, "Back of an empty array");
		return Data()[mSize - 1];
	}

	Iterator begin()
	{
		return MakeIterator<T>(Data());
	}

	Iterator end()
	{
		return MakeIterator<T>(Data() + mSize);
	}

	ConstIterator begin() const
	{
		return MakeIterator<const T>(Data());
	}

	ConstIterator end() const
	{
		return MakeIterator<const T>(Data() + mSize);
	}

	/// Makes room for at least capacity elements without changing the size.
	void Reserve(size_t capacity)
	{
		if (capacity > Capacity())
		{
			Reallocate(capacity);
		}
	}

	/// Grows with value-initialized elements, so numbers start at zero, or shrinks by destroying the tail.
	void Resize(size_t size)
	{
		if (size <= mSize)
		{
			Truncate(size);
			return;
		}

		Reserve(size);

		T* data = Data();

		for (size_t index = mSize; index < size; ++index)
		{
			::new (static_cast<void*>(data + index)) T();
		}

		mSize = size;
		mIteratorSentinel.Invalidate();
	}

	void Resize(size_t size, const T& value)
	{
		if (size <= mSize)
		{
			Truncate(size);
			return;
		}

		const T* source = &value;

		if (size > Capacity())
		{
			const size_t own_index = OwnIndexOf(source);
			Reallocate(size);

			if (own_index != kInvalidIndex)
			{
				source = Data() + own_index;
			}
		}

		T* data = Data();

		for (size_t index = mSize; index < size; ++index)
		{
			::new (static_cast<void*>(data + index)) T(*source);
		}

		mSize = size;
		mIteratorSentinel.Invalidate();
	}

	/// Grows without initializing the new elements, for plain data that is written straight after.
	void ResizeUninitialized(size_t size)
	{
		static_assert(
			std::is_trivially_default_constructible_v<T> && std::is_trivially_destructible_v<T>,
			"ResizeUninitialized is only for plain data");

		Reserve(size);
		mSize = size;
		mIteratorSentinel.Invalidate();
	}

	/// Destroys every element and keeps the capacity.
	void Clear()
	{
		Truncate(0);
	}

	/// Gives up the heap buffer without freeing it and leaves the array empty, for a container that adopts the buffer
	/// and frees it through A. Returns null and leaves the array as it is when its storage can't be handed over.
	[[nodiscard]] T* ReleaseBuffer()
		requires std::is_trivially_copyable_v<T>
	{
		if constexpr (requires(Storage& storage) { storage.Release(); })
		{
			if (mStorage.IsInline())
			{
				return nullptr;
			}

			mSize = 0;
			mIteratorSentinel.Invalidate();

			return mStorage.Release();
		}
		else
		{
			return nullptr;
		}
	}

	/// Shrinks the capacity to the size, moving the elements.
	void Refit()
	{
		if (Capacity() > mSize)
		{
			Reallocate(mSize);
		}
	}

	T& PushBack(const T& value)
	{
		return EmplaceBack(value);
	}

	T& PushBack(T&& value)
	{
		return EmplaceBack(std::move(value));
	}

	template <typename... Args>
	T& EmplaceBack(Args&&... args)
	{
		if (mSize < Capacity())
		{
			T* element = ::new (static_cast<void*>(Data() + mSize)) T(std::forward<Args>(args)...);
			++mSize;
			mIteratorSentinel.Invalidate();

			return *element;
		}

		T value(std::forward<Args>(args)...);
		Reallocate(GrowCapacity(mSize + 1));

		T* element = ::new (static_cast<void*>(Data() + mSize)) T(std::move(value));
		++mSize;
		mIteratorSentinel.Invalidate();

		return *element;
	}

	/// Constructs an element at index, moving the elements from index onward up by one.
	template <typename... Args>
	T& EmplaceAt(size_t index, Args&&... args)
	{
		CR_ASSERT(index <= mSize, "Array insert position out of range");

		if (index == mSize)
		{
			return EmplaceBack(std::forward<Args>(args)...);
		}

		T value(std::forward<Args>(args)...);

		if (mSize == Capacity())
		{
			Reallocate(GrowCapacity(mSize + 1));
		}

		T* data = Data();
		::new (static_cast<void*>(data + mSize)) T(std::move(data[mSize - 1]));

		for (size_t position = mSize - 1; position > index; --position)
		{
			data[position] = std::move(data[position - 1]);
		}

		data[index] = std::move(value);
		++mSize;
		mIteratorSentinel.Invalidate();

		return data[index];
	}

	T& Insert(size_t index, const T& value)
	{
		return EmplaceAt(index, value);
	}

	T& Insert(size_t index, T&& value)
	{
		return EmplaceAt(index, std::move(value));
	}

	/// Copies count elements onto the end.
	void Concat(const T* items, size_t count)
	{
		AppendCopies(items, count);
	}

	template <IsContainerAllocator OtherA>
	void Concat(const Array<T, OtherA>& other)
	{
		AppendCopies(other.Data(), other.Size());
	}

	void PopBack()
	{
		CR_ASSERT(mSize > 0, "PopBack on an empty array");
		Truncate(mSize - 1);
	}

	/// Removes count elements starting at index, keeping the order of the rest.
	void EraseAt(size_t index, size_t count = 1)
	{
		CR_ASSERT(index <= mSize && count <= mSize - index, "Array erase range out of range");

		if (count == 0)
		{
			return;
		}

		T* data = Data();

		for (size_t position = index; position + count < mSize; ++position)
		{
			data[position] = std::move(data[position + count]);
		}

		Truncate(mSize - count);
	}

	/// Removes the element at index by moving the last element into its place, so the order is not kept.
	void EraseAtSwapBack(size_t index)
	{
		CR_ASSERT(index < mSize, "Array index out of range");

		if (index != mSize - 1)
		{
			Data()[index] = std::move(Back());
		}

		PopBack();
	}

	/// Removes the first element equal to value and returns whether one was found.
	bool Remove(const T& value)
	{
		const size_t index = IndexOf(value);

		if (index == kInvalidIndex)
		{
			return false;
		}

		EraseAt(index);

		return true;
	}

	/// Removes every element the predicate accepts, keeping the order of the rest, and returns how many went. The
	/// predicate may be a member pointer.
	template <typename Predicate>
	size_t RemoveIf(Predicate&& predicate)
	{
		const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};
		T* data = Data();
		size_t kept = 0;

		for (size_t index = 0; index < mSize; ++index)
		{
			if (function(static_cast<const T&>(data[index])))
			{
				continue;
			}

			if (kept != index)
			{
				data[kept] = std::move(data[index]);
			}

			++kept;
		}

		const size_t removed = mSize - kept;
		Truncate(kept);

		return removed;
	}

	/// Returns the index of the first element equal to value, or kInvalidIndex.
	size_t IndexOf(const T& value) const
	{
		return CR::IndexOf(*this, value);
	}

	bool Contains(const T& value) const
	{
		return IndexOf(value) != kInvalidIndex;
	}

	template <IsContainerAllocator OtherA>
	bool operator==(const Array<T, OtherA>& other) const
	{
		return mSize == other.Size() && std::equal(Data(), Data() + mSize, other.Data());
	}

private:
	using Storage = typename A::template Allocation<T>;

	template <typename U>
	CR_FORCEINLINE ArrayIterator<U> MakeIterator(U* element) const
	{
#if CR_ASSERTS
		U* begin = const_cast<U*>(static_cast<const T*>(mStorage.GetBuffer()));
		return ArrayIterator<U>(element, begin, begin + mSize, &mIteratorSentinel.Version);
#else
		return element;
#endif
	}

	/// Returns the index of the element pointer points at, or kInvalidIndex when it isn't one of this array's.
	size_t OwnIndexOf(const T* pointer) const
	{
		const uintptr address = reinterpret_cast<uintptr>(pointer);
		const uintptr begin = reinterpret_cast<uintptr>(Data());

		if (mSize == 0 || address < begin || address >= begin + mSize * sizeof(T))
		{
			return kInvalidIndex;
		}

		return (address - begin) / sizeof(T);
	}

	size_t GrowCapacity(size_t needed) const
	{
		return std::max({needed, Capacity() * 2, size_t{4}});
	}

	static void Relocate(T* destination, T* source, size_t count)
	{
		if (count == 0)
		{
			return;
		}

		if constexpr (std::is_trivially_copyable_v<T>)
		{
			Memory::Copy(destination, source, count * sizeof(T));
		}
		else
		{
			for (size_t index = 0; index < count; ++index)
			{
				::new (static_cast<void*>(destination + index)) T(std::move(source[index]));
				source[index].~T();
			}
		}
	}

	/// Moves the elements into new storage of new_capacity. Storage that can't be moved, such as inline
	/// storage, goes through a scratch buffer instead, and fixed storage only checks that new_capacity fits.
	void Reallocate(size_t new_capacity)
	{
		CR_ASSERT(new_capacity >= mSize, "Reallocating below the size");

		if constexpr (IsFixedAllocator<A>)
		{
			CR_ASSERT(new_capacity <= A::kFixedCapacity, "Fixed storage asked for more than it holds");
		}
		else if constexpr (std::is_move_assignable_v<Storage>)
		{
			Storage storage;
			storage.Allocate(mAllocator, new_capacity);

			if (!storage.IsInline())
			{
				Relocate(storage.GetBuffer(), mStorage.GetBuffer(), mSize);
				mStorage.Free(mAllocator);
				mStorage = std::move(storage);
			}
			else if (!mStorage.IsInline())
			{
				T* old_heap = mStorage.Release();
				Relocate(mStorage.GetBuffer(), old_heap, mSize);
				mAllocator.Free(old_heap);
			}
		}
		else
		{
			DynamicAllocation<T> scratch;
			scratch.Allocate(mAllocator, mSize);

			Relocate(scratch.GetBuffer(), mStorage.GetBuffer(), mSize);
			mStorage.Free(mAllocator);

			mStorage.Allocate(mAllocator, new_capacity);
			Relocate(mStorage.GetBuffer(), scratch.GetBuffer(), mSize);

			scratch.Free(mAllocator);
		}

		mIteratorSentinel.Invalidate();
	}

	void AppendCopies(const T* items, size_t count)
	{
		if (count == 0)
		{
			return;
		}

		if (mSize + count > Capacity())
		{
			const size_t own_index = OwnIndexOf(items);
			Reallocate(GrowCapacity(mSize + count));

			if (own_index != kInvalidIndex)
			{
				items = Data() + own_index;
			}
		}

		T* data = Data();

		for (size_t index = 0; index < count; ++index)
		{
			::new (static_cast<void*>(data + mSize + index)) T(items[index]);
		}

		mSize += count;
		mIteratorSentinel.Invalidate();
	}

	void Truncate(size_t size)
	{
		if (size >= mSize)
		{
			return;
		}

		DestroyElements(size, mSize);

		mSize = size;
		mIteratorSentinel.Invalidate();
	}

	void DestroyElements(size_t first, size_t last)
	{
		if constexpr (!std::is_trivially_destructible_v<T>)
		{
			T* data = Data();

			for (size_t index = last; index > first; --index)
			{
				data[index - 1].~T();
			}
		}
	}

	/// Takes other's elements, stealing its heap buffer when the storage allows and moving them otherwise.
	void TakeElements(Array& other)
	{
		if constexpr (std::is_move_assignable_v<Storage>)
		{
			if (!other.mStorage.IsInline())
			{
				mStorage = std::move(other.mStorage);
				mSize = std::exchange(other.mSize, 0);
				other.mIteratorSentinel.Invalidate();
				mIteratorSentinel.Invalidate();

				return;
			}
		}

		mStorage.Allocate(mAllocator, other.mSize);
		Relocate(Data(), other.Data(), other.mSize);
		mSize = std::exchange(other.mSize, 0);
		other.mIteratorSentinel.Invalidate();
		mIteratorSentinel.Invalidate();
	}

	CR_NO_UNIQUE_ADDRESS A mAllocator;
	Storage mStorage;
	size_t mSize = 0;
	CR_NO_UNIQUE_ADDRESS IteratorSentinel mIteratorSentinel;
};

/// Returns a new array of the elements the predicate accepts, in order. The predicate may be a member pointer.
template <typename Container, typename Predicate>
auto Filter(const Container& container, Predicate&& predicate)
{
	const FunctionWrapper<NormalizedType<Predicate>> function{std::forward<Predicate>(predicate)};

	using Element = std::remove_cvref_t<decltype(*std::begin(container))>;

	Array<Element> result;
	result.Reserve(container.Size());

	for (const Element& element : container)
	{
		if (function(element))
		{
			result.PushBack(element);
		}
	}

	return result;
}

/// Returns a new array of what the function gives for each element, in order. The function may be a member pointer.
template <typename Container, typename Function>
auto MapToArray(const Container& container, Function&& function)
{
	const FunctionWrapper<NormalizedType<Function>> wrapper{std::forward<Function>(function)};

	using Element = decltype(*std::begin(container));
	using Result = std::remove_cvref_t<decltype(wrapper(std::declval<Element>()))>;

	Array<Result> result;
	result.Reserve(container.Size());

	for (const auto& element : container)
	{
		result.PushBack(wrapper(element));
	}

	return result;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/FixedAllocator.hpp>
#include <Core/Memory/InlineAllocator.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <utility>

namespace CR {

inline constexpr size_t kByteBufferAlignment = 16;

template <size_t Alignment>
struct alignas(Alignment) ByteBufferBlock
{
	std::byte Bytes[Alignment];
};

template <IsContainerAllocator A = DynamicAllocator, size_t Alignment = kByteBufferAlignment>
class BasicByteBuffer
{
	static_assert(IsPowerOfTwo(Alignment), "A byte buffer's alignment must be a power of two");

	template <IsContainerAllocator OtherA, size_t OtherAlignment>
	friend class BasicByteBuffer;

public:
	using AllocatorType = A;

	BasicByteBuffer() = default;

	explicit BasicByteBuffer(size_t count, bool zeroize = true)
	{
		AllocateBytes(count);
		mSize = count;

		if (zeroize && count != 0)
		{
			Memory::Fill(Data(), 0, count);
		}
	}

	explicit BasicByteBuffer(size_t count, const void* data)
	{
		CopyFrom(count, data);
	}

	explicit BasicByteBuffer(ConstByteView view)
	{
		CopyFrom(view.Size(), view.Data());
	}

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	BasicByteBuffer(Array<T, A>&& array)
	{
		TakeArray(array);
	}

	BasicByteBuffer(const BasicByteBuffer&) = delete;
	BasicByteBuffer& operator=(const BasicByteBuffer&) = delete;

	BasicByteBuffer(BasicByteBuffer&& other) noexcept
	{
		TakeStorage(other);
	}

	BasicByteBuffer& operator=(BasicByteBuffer&& other) noexcept
	{
		if (this == &other)
		{
			return *this;
		}

		Clear();
		TakeStorage(other);

		return *this;
	}

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	BasicByteBuffer& operator=(Array<T, A>&& array)
	{
		Clear();
		TakeArray(array);

		return *this;
	}

	~BasicByteBuffer()
	{
		mStorage.Free(mAllocator);
	}

	CR_FORCEINLINE void Write(size_t count, size_t offset, const void* data)
	{
		if (count == 0)
		{
			return;
		}

		CR_ASSERT(IsRangeInside(offset, count, mSize), "ByteBuffer write out of range");
		Memory::Copy(Data() + offset, static_cast<const std::byte*>(data), count);
	}

	CR_FORCEINLINE void Fill(size_t count, size_t offset, std::byte value)
	{
		if (count == 0)
		{
			return;
		}

		CR_ASSERT(IsRangeInside(offset, count, mSize), "ByteBuffer fill out of range");
		Memory::Fill(Data() + offset, static_cast<uint8>(value), count);
	}

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	void Insert(const T& value)
	{
		InsertRaw(&value, sizeof(T));
	}

	void InsertRaw(const void* data, size_t count)
	{
		if (count == 0)
		{
			return;
		}

		CR_ASSERT(data != nullptr, "InsertRaw given no data");
		CR_ASSERT(count <= std::numeric_limits<size_t>::max() - mSize, "ByteBuffer append overflows its size");
		const std::byte* source = static_cast<const std::byte*>(data);

		if (count > mCapacity - mSize)
		{
			const size_t own_offset = OwnOffsetOf(source);
			Reallocate(std::max(mSize + count, mCapacity * 2));

			if (own_offset != kInvalidIndex)
			{
				source = Data() + own_offset;
			}
		}

		Memory::Copy(Data() + mSize, source, count);
		mSize += count;
	}

	Array<std::byte, A> ToArray() const
	{
		Array<std::byte, A> bytes;

		if (mSize != 0)
		{
			bytes.ResizeUninitialized(mSize);
			Memory::Copy(bytes.Data(), Data(), mSize);
		}

		return bytes;
	}

	CR_FORCEINLINE ByteView ToByteView(size_t offset = 0, size_t size = kInvalidIndex)
	{
		CR_ASSERT(offset <= mSize, "ByteBuffer view starts past the end");
		return ByteView(Data() + offset, std::min(size, mSize - offset));
	}

	CR_FORCEINLINE ConstByteView ToByteView(size_t offset = 0, size_t size = kInvalidIndex) const
	{
		CR_ASSERT(offset <= mSize, "ByteBuffer view starts past the end");
		return ConstByteView(Data() + offset, std::min(size, mSize - offset));
	}

	CR_FORCEINLINE std::byte* Data()
	{
		return reinterpret_cast<std::byte*>(mStorage.GetBuffer());
	}

	CR_FORCEINLINE const std::byte* Data() const
	{
		return reinterpret_cast<const std::byte*>(mStorage.GetBuffer());
	}

	void SetData(size_t count, const void* data)
	{
		CR_ASSERT(
			count == 0 || OwnOffsetOf(static_cast<const std::byte*>(data)) == kInvalidIndex,
			"SetData given bytes from the same buffer");

		Clear();
		CopyFrom(count, data);
	}

	CR_FORCEINLINE size_t Size() const
	{
		return mSize;
	}

	void SetSize(size_t size, bool zeroize = true)
	{
		if (size == mSize)
		{
			return;
		}

		const size_t old_size = mSize;

		if (size > mCapacity)
		{
			SetCapacity(size);
		}

		mSize = size;

		if (size > old_size && zeroize)
		{
			Memory::Fill(Data() + old_size, 0, size - old_size);
		}
	}

	CR_FORCEINLINE size_t GetCapacity() const
	{
		return mCapacity;
	}

	void SetCapacity(size_t capacity)
	{
		if ((mStorage.IsInline() && capacity <= mCapacity) || ElementCount(capacity) * kElementSize == mCapacity)
		{
			mSize = std::min(mSize, capacity);

			return;
		}

		Reallocate(capacity);
		CR_ASSERT(mCapacity >= capacity, "ByteBuffer capacity below the size asked for");
	}

	bool Read(size_t offset, size_t count, std::byte* out_values) const
	{
		CR_ASSERT(out_values != nullptr, "ByteBuffer read into no output");

		if (offset >= mSize || !IsRangeInside(offset, count, mSize))
		{
			return false;
		}

		Memory::Copy(out_values, Data() + offset, count);

		return true;
	}

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	bool Read(size_t offset, T* out) const
	{
		CR_ASSERT(out != nullptr, "ByteBuffer read into no output");

		if (offset >= mSize || !IsRangeInside(offset, sizeof(T), mSize))
		{
			return false;
		}

		Memory::Copy(reinterpret_cast<std::byte*>(out), Data() + offset, sizeof(T));

		return true;
	}

	CR_FORCEINLINE bool Any() const
	{
		return mSize != 0;
	}

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mSize == 0;
	}

	CR_FORCEINLINE std::byte& operator[](size_t index)
	{
		CR_ASSERT(index < mSize, "ByteBuffer index out of range");
		return Data()[index];
	}

	CR_FORCEINLINE std::byte operator[](size_t index) const
	{
		CR_ASSERT(index < mSize, "ByteBuffer index out of range");
		return Data()[index];
	}

	template <IsContainerAllocator OtherA, size_t OtherAlignment>
	bool operator==(const BasicByteBuffer<OtherA, OtherAlignment>& other) const
	{
		return mSize == other.mSize && (mSize == 0 || Memory::Compare(Data(), other.Data(), mSize) == 0);
	}

	template <IsContainerAllocator OtherA = A, size_t OtherAlignment = Alignment>
	[[nodiscard]] BasicByteBuffer<OtherA, OtherAlignment> Copy() const
	{
		return BasicByteBuffer<OtherA, OtherAlignment>(mSize, Data());
	}

	void Clear()
	{
		mStorage.Free(mAllocator);
		mSize = 0;
		mCapacity = StorageCapacity();
	}

	uint64 GetHash() const
	{
		return HashBytes(Data(), mSize);
	}

private:
	static constexpr bool kIsFixed = IsFixedAllocator<A>;

	using Element = std::conditional_t<kIsFixed, std::byte, ByteBufferBlock<Alignment>>;
	using Storage = typename A::template Allocation<Element>;

	static constexpr size_t kElementSize = sizeof(Element);

	static_assert(alignof(Storage) >= Alignment || !kIsFixed, "A fixed byte buffer's storage is less aligned than it");

	static size_t ElementCount(size_t bytes)
	{
		CR_ASSERT(bytes <= std::numeric_limits<size_t>::max() - (kElementSize - 1), "ByteBuffer size overflows");

		return AlignUp(bytes, kElementSize) / kElementSize;
	}

	static std::byte* BytesOf(Element* elements)
	{
		return reinterpret_cast<std::byte*>(elements);
	}

	size_t StorageCapacity() const
	{
		return mStorage.GetCapacity() * kElementSize;
	}

	size_t OwnOffsetOf(const std::byte* pointer) const
	{
		const std::byte* begin = Data();

		if (mSize == 0 || pointer < begin || pointer >= begin + mSize)
		{
			return kInvalidIndex;
		}

		return static_cast<size_t>(pointer - begin);
	}

	void AllocateBytes(size_t count)
	{
		mStorage.Allocate(mAllocator, ElementCount(count));
		mCapacity = StorageCapacity();
	}

	void CopyFrom(size_t count, const void* data)
	{
		if (count == 0)
		{
			return;
		}

		CR_ASSERT(data != nullptr, "ByteBuffer copy from no data");
		AllocateBytes(count);
		Memory::Copy(Data(), static_cast<const std::byte*>(data), count);
		mSize = count;
	}

	void Reallocate(size_t capacity)
	{
		const size_t kept = std::min(mSize, capacity);

		if constexpr (kIsFixed)
		{
			CR_ASSERT(capacity <= mCapacity, "FixedByteBuffer asked for more bytes than it holds");
		}
		else if constexpr (std::is_move_assignable_v<Storage>)
		{
			Storage storage;
			storage.Allocate(mAllocator, ElementCount(capacity));

			if (kept != 0)
			{
				Memory::Copy(BytesOf(storage.GetBuffer()), Data(), kept);
			}

			mStorage.Free(mAllocator);
			mStorage = std::move(storage);
		}
		else
		{
			DynamicAllocation<Element> scratch;
			scratch.Allocate(mAllocator, ElementCount(kept));

			if (kept != 0)
			{
				Memory::Copy(BytesOf(scratch.GetBuffer()), Data(), kept);
			}

			mStorage.Free(mAllocator);
			mStorage.Allocate(mAllocator, ElementCount(capacity));

			if (kept != 0)
			{
				Memory::Copy(Data(), BytesOf(scratch.GetBuffer()), kept);
			}

			scratch.Free(mAllocator);
		}

		mSize = kept;
		mCapacity = StorageCapacity();
	}

	void TakeStorage(BasicByteBuffer& other)
	{
		if constexpr (requires(Storage& storage, Element* elements) {
						  storage.TakeOwnership(elements, size_t{});
						  storage.Release();
					  })
		{
			if (!other.mStorage.IsInline())
			{
				const size_t capacity = other.mStorage.GetCapacity();
				mStorage.TakeOwnership(other.mStorage.Release(), capacity);
				mSize = std::exchange(other.mSize, 0);
				mCapacity = std::exchange(other.mCapacity, other.StorageCapacity());

				return;
			}
		}

		CopyFrom(other.mSize, other.Data());
		other.Clear();
	}

	template <typename T>
	void TakeArray(Array<T, A>& array)
	{
		const size_t size = array.Size() * sizeof(T);
		const size_t capacity = array.Capacity() * sizeof(T);

		if constexpr (requires(Storage& storage, Element* elements) { storage.TakeOwnership(elements, size_t{}); })
		{
			if (array.Data() != nullptr && IsAligned(array.Data(), Alignment))
			{
				T* buffer = array.ReleaseBuffer();

				if (buffer != nullptr)
				{
					mStorage.TakeOwnership(reinterpret_cast<Element*>(buffer), capacity / kElementSize);
					mSize = size;
					mCapacity = capacity;

					return;
				}
			}
		}

		CopyFrom(size, array.Data());
		array.Clear();
		array.Refit();
	}

	CR_NO_UNIQUE_ADDRESS A mAllocator;
	Storage mStorage;
	size_t mSize = 0;
	size_t mCapacity = StorageCapacity();
};

using ByteBuffer = BasicByteBuffer<DynamicAllocator>;

template <size_t N>
using FixedByteBuffer = BasicByteBuffer<FixedAllocator<N, kByteBufferAlignment>>;

} // namespace CR

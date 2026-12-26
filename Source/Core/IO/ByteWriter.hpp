// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Types.hpp>

#include <bit>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <utility>

namespace CR {

template <typename T>
concept IsByteWriterScalar = std::is_arithmetic_v<T> || std::is_enum_v<T>;

class ByteWriter
{
public:
	ByteWriter() = default;

	CR_FORCEINLINE size_t Position() const
	{
		return mBuffer.Size();
	}

	CR_FORCEINLINE size_t Size() const
	{
		return mBuffer.Size();
	}

	CR_FORCEINLINE ConstByteView View() const
	{
		return mBuffer.ToByteView();
	}

	ByteBuffer TakeBuffer()
	{
		return std::move(mBuffer);
	}

	void Clear()
	{
		mBuffer.SetSize(0);
	}

	void Reserve(size_t capacity)
	{
		if (capacity > mBuffer.GetCapacity())
		{
			mBuffer.SetCapacity(capacity);
		}
	}

	void Skip(size_t count)
	{
		mBuffer.SetSize(mBuffer.Size() + count, false);
	}

	void WriteAt(size_t offset, const void* data, size_t count)
	{
		mBuffer.Write(count, offset, data);
	}

	void Write(const void* data, size_t count)
	{
		mBuffer.InsertRaw(data, count);
	}

	void WriteView(ConstByteView view)
	{
		mBuffer.InsertRaw(view.Data(), view.Size());
	}

	template <typename T>
		requires IsByteWriterScalar<T>
	void Write(T value)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			const uint8 byte = value ? 1 : 0;
			mBuffer.InsertRaw(&byte, 1);
		}
		else if constexpr (std::is_enum_v<T>)
		{
			Write(std::to_underlying(value));
		}
		else if constexpr (std::is_floating_point_v<T>)
		{
			using Bits = std::conditional_t<sizeof(T) == 4, uint32, uint64>;
			static_assert(sizeof(T) == sizeof(Bits), "ByteWriter writes 32 and 64-bit floats only");
			Write(std::bit_cast<Bits>(value));
		}
		else
		{
			const T little = ToLittleEndian(value);
			mBuffer.InsertRaw(&little, sizeof(T));
		}
	}

	void WriteString(StringView text)
	{
		CR_ASSERT(text.Size() <= std::numeric_limits<uint32>::max(), "A string is too long for its uint32 length");
		Write(static_cast<uint32>(text.Size()));

		if (!text.IsEmpty())
		{
			mBuffer.InsertRaw(text.Data(), text.Size());
		}
	}

	template <typename T, typename A>
		requires std::is_trivially_copyable_v<T>
	void WriteCountedArray(const Array<T, A>& values)
	{
		CR_ASSERT(values.Size() <= std::numeric_limits<uint32>::max(), "An array is too long for its uint32 count");
		Write(static_cast<uint32>(values.Size()));

		if (!values.IsEmpty())
		{
			mBuffer.InsertRaw(values.Data(), values.Size() * sizeof(T));
		}
	}

private:
	template <typename T>
	CR_FORCEINLINE static T ToLittleEndian(T value)
	{
		if constexpr (std::endian::native == std::endian::big && sizeof(T) > 1)
		{
			return std::byteswap(value);
		}
		else
		{
			return value;
		}
	}

	ByteBuffer mBuffer;
};

} // namespace CR

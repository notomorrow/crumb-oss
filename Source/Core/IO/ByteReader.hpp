// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Macros.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Types.hpp>

#include <cstddef>
#include <type_traits>

namespace CR {

class MemoryByteReader
{
public:
	explicit MemoryByteReader(ConstByteView bytes) : mBytes(bytes) {}

	CR_FORCEINLINE size_t Position() const
	{
		return mPosition;
	}

	CR_FORCEINLINE size_t Max() const
	{
		return mBytes.Size();
	}

	CR_FORCEINLINE size_t Remaining() const
	{
		return mBytes.Size() - mPosition;
	}

	bool Seek(size_t offset)
	{
		if (offset > mBytes.Size())
		{
			return false;
		}

		mPosition = offset;

		return true;
	}

	bool Skip(size_t count)
	{
		if (count > Remaining())
		{
			return false;
		}

		mPosition += count;

		return true;
	}

	bool ReadView(size_t count, ConstByteView& out_view)
	{
		if (count > Remaining())
		{
			return false;
		}

		out_view = ConstByteView(mBytes.Data() + mPosition, count);
		mPosition += count;

		return true;
	}

	bool Read(void* out, size_t count)
	{
		if (count > Remaining())
		{
			return false;
		}

		if (count != 0)
		{
			Memory::Copy(static_cast<std::byte*>(out), mBytes.Data() + mPosition, count);
		}

		mPosition += count;

		return true;
	}

	template <typename T>
		requires std::is_trivially_copyable_v<T>
	CR_FORCEINLINE bool Read(T& out)
	{
		return Read(&out, sizeof(T));
	}

private:
	ConstByteView mBytes;
	size_t mPosition = 0;
};

} // namespace CR

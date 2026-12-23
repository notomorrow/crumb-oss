// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <doctest/doctest.h>

#include <Core/IO/ByteWriter.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Protocol/Message.hpp>

#include <string>

namespace CR::Test {


inline ContentHash MakeHash(uint64 seed)
{
	ContentHash hash;
	uint64 state = seed * 0x9E3779B97F4A7C15ull + 1;

	for (size_t index = 0; index < ContentHash::kSize; ++index)
	{
		state ^= state >> 29;
		state *= 0xBF58476D1CE4E5B9ull;
		hash.Bytes[index] = static_cast<uint8>(state >> 56);
	}

	return hash;
}


template <IsMessage T>
ByteBuffer Encode(const T& message)
{
	ByteWriter writer;
	message.Write(writer);

	return writer.TakeBuffer();
}

inline bool BytesEqual(ConstByteView left, ConstByteView right)
{
	return left.Size() == right.Size() && (left.Size() == 0 || Memory::Compare(left.Data(), right.Data(), left.Size()) == 0);
}


template <IsMessage T>
bool RoundTrips(const T& message)
{
	const ByteBuffer bytes = Encode(message);
	Result<T> back = DecodeMessage<T>(bytes.ToByteView());

	if (!back)
	{
		const StringView error = back.error().Message();
		MESSAGE(std::string(error.Data(), error.Size()));

		return false;
	}

	const ByteBuffer again = Encode(*back);

	return BytesEqual(bytes.ToByteView(), again.ToByteView());
}



template <IsMessage T>
bool RejectsCutsAndTrailing(const T& message, size_t stride = 1)
{
	const ByteBuffer bytes = Encode(message);

	for (size_t size = 0; size < bytes.Size(); size += stride)
	{
		if (DecodeMessage<T>(bytes.ToByteView().First(size)))
		{
			MESSAGE("A cut to " << size << " of " << bytes.Size() << " bytes decoded");

			return false;
		}
	}

	if (bytes.Size() > 0 && DecodeMessage<T>(bytes.ToByteView().First(bytes.Size() - 1)))
	{
		return false;
	}

	ByteWriter longer;
	longer.WriteView(bytes.ToByteView());
	longer.Write(uint8(0));

	return !DecodeMessage<T>(longer.View());
}


template <IsMessage T>
bool IsRefused(const T& message)
{
	const ByteBuffer bytes = Encode(message);

	return !DecodeMessage<T>(bytes.ToByteView());
}


inline String MakeText(size_t size, char letter = 'a')
{
	String text;
	text.Resize(size, letter);

	return text;
}


inline String MakeLongStreamPath(size_t size)
{
	String path;

	while (path.Size() < size)
	{
		if (!path.IsEmpty())
		{
			path.PushBack('/');
		}

		const size_t left = size - path.Size();
		const size_t segment = left > 255 ? (left - 255 >= 2 ? 255 : left - 2) : left;

		for (size_t index = 0; index < segment; ++index)
		{
			path.PushBack(static_cast<char>('a' + index % 26));
		}
	}

	return path;
}

} // namespace CR::Test

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Types.hpp>

namespace CR {


inline ByteBuffer MakeRandomBytes(size_t size, uint64 seed)
{
	ByteBuffer bytes(size, false);
	std::byte* data = bytes.Data();
	uint64 state = seed;

	for (size_t offset = 0; offset < size; offset += sizeof(uint64))
	{
		state += 0x9E3779B97F4A7C15ull;
		uint64 value = state;
		value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
		value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
		value ^= value >> 31;

		const size_t count = size - offset < sizeof(uint64) ? size - offset : sizeof(uint64);
		Memory::Copy(data + offset, reinterpret_cast<const std::byte*>(&value), count);
	}

	return bytes;
}


inline ByteBuffer MakeVectorInput(size_t size)
{
	ByteBuffer bytes(size, false);

	for (size_t index = 0; index < size; ++index)
	{
		bytes.Data()[index] = static_cast<std::byte>(index % 251);
	}

	return bytes;
}

} // namespace CR

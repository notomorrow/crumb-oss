// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <bit>
#include <type_traits>
#include <utility>

namespace CR {

inline constexpr size_t kMaxWireNameSize = 256;
inline constexpr size_t kMaxWireSecretSize = 1024;
inline constexpr size_t kMaxWireTextSize = 64 * kKiB;

template <typename T>
	requires IsByteWriterScalar<T> && (!std::is_same_v<T, bool>)
Result<> ReadWire(MemoryByteReader& reader, T& out_value, StringView field)
{
	if (!reader.Read(out_value))
	{
		return CR_MAKE_ERROR("A message is cut off where it should hold {}", field);
	}

	if constexpr (std::endian::native == std::endian::big && sizeof(T) > 1 && std::is_integral_v<T>)
	{
		out_value = std::byteswap(out_value);
	}
	else if constexpr (std::endian::native == std::endian::big && sizeof(T) > 1 && std::is_enum_v<T>)
	{
		out_value = static_cast<T>(std::byteswap(std::to_underlying(out_value)));
	}

	return {};
}

template <IsDeclaredEnum E>
Result<> ReadWireEnum(MemoryByteReader& reader, E& out_value, StringView field)
{
	CR_TRY(ReadWire(reader, out_value, field));

	if (!GetEnum<E>().Contains(out_value))
	{
		return CR_MAKE_ERROR("A message has {} for {}, which isn't a known value", std::to_underlying(out_value), field);
	}

	return {};
}

Result<> ReadWireBool(MemoryByteReader& reader, bool& out_value, StringView field);

Result<> ReadWireString(MemoryByteReader& reader, String& out_text, size_t max_size, StringView field);

Result<uint32> ReadWireCount(
	MemoryByteReader& reader,
	size_t max_count,
	size_t min_element_size,
	StringView field);

Result<> ReadWireView(MemoryByteReader& reader, size_t count, ConstByteView& out_view, StringView field);

Result<> CheckWireEnd(const MemoryByteReader& reader, StringView message_name);

} // namespace CR

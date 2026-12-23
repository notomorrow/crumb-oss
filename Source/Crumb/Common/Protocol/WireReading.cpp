// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/WireReading.hpp>

#include <Core/Utf8.hpp>

namespace CR {

Result<> ReadWireBool(MemoryByteReader& reader, bool& out_value, StringView field)
{
	uint8 byte = 0;
	CR_TRY(ReadWire(reader, byte, field));

	if (byte > 1)
	{
		return CR_MAKE_ERROR("A message has {} for {}, which should be 0 or 1", byte, field);
	}

	out_value = byte == 1;

	return {};
}

Result<> ReadWireString(MemoryByteReader& reader, String& out_text, size_t max_size, StringView field)
{
	uint32 size = 0;
	CR_TRY(ReadWire(reader, size, field));

	if (size > max_size)
	{
		return CR_MAKE_ERROR("A message gives {} as {} bytes, more than the {} allowed", field, size, max_size);
	}

	ConstByteView bytes;

	if (!reader.ReadView(size, bytes))
	{
		return CR_MAKE_ERROR(
			"A message gives {} as {} bytes, but only {} are left",
			field,
			size,
			reader.Remaining());
	}

	const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());

	if (!IsValidUtf8(text))
	{
		return CR_MAKE_ERROR("A message gives {} as text that isn't valid UTF-8", field);
	}

	out_text = text;

	return {};
}

Result<uint32> ReadWireCount(
	MemoryByteReader& reader,
	size_t max_count,
	size_t min_element_size,
	StringView field)
{
	uint32 count = 0;
	CR_TRY(ReadWire(reader, count, field));

	if (count > max_count)
	{
		return CR_MAKE_ERROR("A message has {} {}, more than the {} allowed", count, field, max_count);
	}

	if (min_element_size != 0 && count > reader.Remaining() / min_element_size)
	{
		return CR_MAKE_ERROR(
			"A message has {} {}, more than its {} bytes left could hold",
			count,
			field,
			reader.Remaining());
	}

	return count;
}

Result<> ReadWireView(MemoryByteReader& reader, size_t count, ConstByteView& out_view, StringView field)
{
	if (!reader.ReadView(count, out_view))
	{
		return CR_MAKE_ERROR("A message is cut off where it should hold {} bytes of {}", count, field);
	}

	return {};
}

Result<> CheckWireEnd(const MemoryByteReader& reader, StringView message_name)
{
	if (reader.Remaining() != 0)
	{
		return CR_MAKE_ERROR("A {} message has {} bytes past its last field", message_name, reader.Remaining());
	}

	return {};
}

} // namespace CR

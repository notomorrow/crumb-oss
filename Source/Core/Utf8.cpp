// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Utf8.hpp>

#include <Core/Memory/Memory.hpp>

#include <cstring>

namespace CR {

bool ReadUtf8CodePoint(StringView text, size_t& index, uint32& out_code_point)
{
	if (index >= text.Size())
	{
		return false;
	}

	const uint8 first = static_cast<uint8>(text[index]);
	size_t length = 0;
	uint32 code_point = 0;
	uint32 minimum = 0;

	if (first < 0x80)
	{
		length = 1;
		code_point = first;
	}
	else if ((first & 0xE0) == 0xC0)
	{
		length = 2;
		code_point = first & 0x1F;
		minimum = 0x80;
	}
	else if ((first & 0xF0) == 0xE0)
	{
		length = 3;
		code_point = first & 0x0F;
		minimum = 0x800;
	}
	else if ((first & 0xF8) == 0xF0)
	{
		length = 4;
		code_point = first & 0x07;
		minimum = 0x10000;
	}
	else
	{
		return false;
	}

	if (index + length > text.Size())
	{
		return false;
	}

	for (size_t offset = 1; offset < length; ++offset)
	{
		const uint8 next = static_cast<uint8>(text[index + offset]);

		if ((next & 0xC0) != 0x80)
		{
			return false;
		}

		code_point = (code_point << 6) | (next & 0x3F);
	}

	if (code_point < minimum || code_point > 0x10FFFF || (code_point >= 0xD800 && code_point <= 0xDFFF))
	{
		return false;
	}

	index += length;
	out_code_point = code_point;

	return true;
}

bool AppendUtf8CodePoint(uint32 code_point, String& out_text)
{
	if (code_point > 0x10FFFF || (code_point >= 0xD800 && code_point <= 0xDFFF))
	{
		return false;
	}

	char bytes[4];
	size_t length = 0;

	if (code_point < 0x80)
	{
		bytes[length++] = static_cast<char>(code_point);
	}
	else if (code_point < 0x800)
	{
		bytes[length++] = static_cast<char>(0xC0 | (code_point >> 6));
		bytes[length++] = static_cast<char>(0x80 | (code_point & 0x3F));
	}
	else if (code_point < 0x10000)
	{
		bytes[length++] = static_cast<char>(0xE0 | (code_point >> 12));
		bytes[length++] = static_cast<char>(0x80 | ((code_point >> 6) & 0x3F));
		bytes[length++] = static_cast<char>(0x80 | (code_point & 0x3F));
	}
	else
	{
		bytes[length++] = static_cast<char>(0xF0 | (code_point >> 18));
		bytes[length++] = static_cast<char>(0x80 | ((code_point >> 12) & 0x3F));
		bytes[length++] = static_cast<char>(0x80 | ((code_point >> 6) & 0x3F));
		bytes[length++] = static_cast<char>(0x80 | (code_point & 0x3F));
	}

	out_text.Append(StringView(bytes, length));

	return true;
}

bool IsValidUtf8(StringView text)
{
	const char* data = text.Data();
	const size_t size = text.Size();
	size_t index = 0;
	uint32 code_point = 0;

	while (index < size)
	{
		while (index + sizeof(uint64) <= size)
		{
			uint64 word = 0;
			Memory::Copy<void>(&word, data + index, sizeof(uint64));

			if ((word & 0x8080808080808080ull) != 0)
			{
				break;
			}

			index += sizeof(uint64);
		}

		while (index < size && static_cast<uint8>(data[index]) < 0x80)
		{
			++index;
		}

		if (index < size && !ReadUtf8CodePoint(text, index, code_point))
		{
			return false;
		}
	}

	return true;
}

bool HasNullCharacter(StringView text)
{
	return !text.IsEmpty() && std::memchr(text.Data(), '\0', text.Size()) != nullptr;
}

StringView TruncateUtf8(StringView text, size_t max_bytes)
{
	if (text.Size() <= max_bytes)
	{
		return text;
	}

	size_t length = max_bytes;

	while (length > 0 && IsUtf8ContinuationByte(text[length]))
	{
		--length;
	}

	return text.Substring(0, length);
}

} // namespace CR

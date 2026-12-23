// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/TextContent.hpp>

#include <Core/Containers/StringView.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Utf8.hpp>

#include <algorithm>
#include <cstring>

namespace CR {

namespace {

constexpr uint64 kHighBits = 0x8080808080808080ull;

size_t GetUtf8SequenceLength(uint8 lead)
{
	if ((lead & 0xE0) == 0xC0)
	{
		return 2;
	}

	if ((lead & 0xF0) == 0xE0)
	{
		return 3;
	}

	if ((lead & 0xF8) == 0xF0)
	{
		return 4;
	}

	return 0;
}

bool IsCompletableUtf8(StringView tail)
{
	const size_t length = GetUtf8SequenceLength(static_cast<uint8>(tail[0]));

	if (length <= tail.Size())
	{
		return false;
	}

	for (const uint8 pad : {uint8{0x80}, uint8{0xBF}})
	{
		char bytes[4];
		Memory::Copy(bytes, tail.Data(), tail.Size());

		for (size_t index = tail.Size(); index < length; ++index)
		{
			bytes[index] = static_cast<char>(pad);
		}

		size_t index = 0;
		uint32 code_point = 0;

		if (ReadUtf8CodePoint(StringView(bytes, length), index, code_point))
		{
			return true;
		}
	}

	return false;
}

} // namespace

bool IsTextContent(ConstByteView bytes, bool is_prefix)
{
	const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
	const size_t null_scan_size = std::min(text.Size(), kTextNullScanSize);

	if (null_scan_size != 0 && std::memchr(text.Data(), 0, null_scan_size) != nullptr)
	{
		return false;
	}

	size_t index = 0;
	uint32 code_point = 0;

	while (index < text.Size())
	{
		if (index + 8 <= text.Size())
		{
			uint64 word = 0;
			Memory::Copy(static_cast<void*>(&word), static_cast<const void*>(text.Data() + index), sizeof(word));

			if ((word & kHighBits) == 0)
			{
				index += 8;
				continue;
			}
		}

		if (static_cast<uint8>(text[index]) < 0x80)
		{
			++index;
			continue;
		}

		if (!ReadUtf8CodePoint(text, index, code_point))
		{
			const size_t remaining = text.Size() - index;

			return is_prefix && remaining < 4 && IsCompletableUtf8(text.Substring(index));
		}
	}

	return true;
}

} // namespace CR

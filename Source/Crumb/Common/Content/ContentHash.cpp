// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/ContentHash.hpp>

namespace CR {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

int32 HexValue(char character)
{
	if (character >= '0' && character <= '9')
	{
		return character - '0';
	}

	if (character >= 'a' && character <= 'f')
	{
		return character - 'a' + 10;
	}

	if (character >= 'A' && character <= 'F')
	{
		return character - 'A' + 10;
	}

	return -1;
}

} // namespace

Optional<ContentHash> ContentHash::TryParse(StringView text)
{
	if (text.Size() != kTextLength)
	{
		return {};
	}

	ContentHash hash;

	for (size_t index = 0; index < kSize; ++index)
	{
		const int32 high = HexValue(text[index * 2]);
		const int32 low = HexValue(text[index * 2 + 1]);

		if (high < 0 || low < 0)
		{
			return {};
		}

		hash.Bytes[index] = static_cast<uint8>((high << 4) | low);
	}

	return hash;
}

String ContentHash::ToString() const
{
	char text[kTextLength];
	WriteText(text);

	return StringView(text, kTextLength);
}

void ContentHash::WriteText(char (&out_text)[kTextLength]) const
{
	for (size_t index = 0; index < kSize; ++index)
	{
		out_text[index * 2] = kHexDigits[Bytes[index] >> 4];
		out_text[index * 2 + 1] = kHexDigits[Bytes[index] & 0xF];
	}
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

namespace CR {

constexpr bool IsWhitespaceCharacter(char character)
{
	return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

constexpr bool IsAsciiLetter(char character)
{
	return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

constexpr bool IsDigitCharacter(char character)
{
	return character >= '0' && character <= '9';
}

constexpr bool IsAsciiAlphanumeric(char character)
{
	return IsAsciiLetter(character) || IsDigitCharacter(character);
}

constexpr bool IsHexDigitCharacter(char character)
{
	return IsDigitCharacter(character) ||
	       (character >= 'a' && character <= 'f') ||
	       (character >= 'A' && character <= 'F');
}

constexpr bool IsIdentifierStartCharacter(char character)
{
	return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || character == '_';
}

constexpr bool IsIdentifierCharacter(char character)
{
	return IsIdentifierStartCharacter(character) || IsDigitCharacter(character);
}

constexpr bool IsUtf8ContinuationByte(char byte)
{
	return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
}

constexpr char ToLowerAscii(char character)
{
	if (character >= 'A' && character <= 'Z')
	{
		return static_cast<char>(character - 'A' + 'a');
	}

	return character;
}

constexpr bool IsUpperAscii(char character)
{
	return character >= 'A' && character <= 'Z';
}

constexpr bool IsLowerAscii(char character)
{
	return character >= 'a' && character <= 'z';
}

constexpr char ToUpperAscii(char character)
{
	if (character >= 'a' && character <= 'z')
	{
		return static_cast<char>(character - 'a' + 'A');
	}

	return character;
}

constexpr bool IsCaseWordStart(char previous, char current, char next)
{
	const bool lower_to_upper = IsLowerAscii(previous) && IsUpperAscii(current);
	const bool capitals_end = IsUpperAscii(previous) && IsUpperAscii(current) && IsLowerAscii(next);

	return lower_to_upper || capitals_end;
}

} // namespace CR

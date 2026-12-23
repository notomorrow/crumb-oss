// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Characters.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <type_traits>

namespace CR {


inline bool IsIdentifier(StringView text)
{
	if (text.IsEmpty() || !IsIdentifierStartCharacter(text[0]))
	{
		return false;
	}

	for (const char character : text)
	{
		if (!IsIdentifierCharacter(character))
		{
			return false;
		}
	}

	return true;
}


inline int TakeHexPrefix(const char*& begin, const char* end)
{
	if (end - begin > 2 && begin[0] == '0' && (begin[1] == 'x' || begin[1] == 'X'))
	{
		begin += 2;
		return 16;
	}

	return 10;
}



template <typename T>
bool ParseNumberText(StringView text, T& out_value)
{
	const char* begin = text.Data();
	const char* end = begin + text.Size();

	if constexpr (std::is_floating_point_v<T>)
	{
		const auto result = std::from_chars(begin, end, out_value);
		return result.ec == std::errc() && result.ptr == end;
	}
	else
	{
		const bool negative = begin != end && *begin == '-';

		if (negative)
		{
			++begin;
		}

		const int base = TakeHexPrefix(begin, end);
		std::make_unsigned_t<T> magnitude{};
		const auto result = std::from_chars(begin, end, magnitude, base);

		if (result.ec != std::errc() || result.ptr != end)
		{
			return false;
		}

		if constexpr (std::is_signed_v<T>)
		{
			using Unsigned = std::make_unsigned_t<T>;
			Unsigned limit = Unsigned(std::numeric_limits<T>::max());

			if (negative)
			{
				++limit;
			}

			if (magnitude > limit)
			{
				return false;
			}

			out_value = negative ? T(Unsigned(0) - magnitude) : T(magnitude);
		}
		else
		{
			if (negative && magnitude != 0)
			{
				return false;
			}

			out_value = T(magnitude);
		}

		return true;
	}
}



template <typename T>
bool ParseIntegerText(StringView text, T& out_value)
{
	const char* begin = text.Data();
	const char* end = begin + text.Size();
	const int base = TakeHexPrefix(begin, end);
	const auto result = std::from_chars(begin, end, out_value, base);

	return result.ec == std::errc() && result.ptr == end;
}




inline bool ParseClampedInteger(
	StringView text,
	bool is_float,
	int64 min,
	uint64 max,
	uint64& out_bits,
	bool& out_clamped)
{
	if (is_float)
	{
		float64 number = 0.0;

		if (!ParseNumberText(text, number) || std::isnan(number))
		{
			return false;
		}

		const float64 lowest = float64(min);
		const float64 past_max = std::ldexp(1.0, std::bit_width(max));
		const float64 whole = std::trunc(number);
		out_clamped |= whole < lowest || whole >= past_max;

		if (number >= past_max)
		{
			out_bits = max;
		}
		else if (min < 0)
		{
			out_bits = uint64(int64(std::max(number, lowest)));
		}
		else
		{
			out_bits = uint64(std::max(number, 0.0));
		}

		return true;
	}

	int64 signed_value = 0;
	uint64 unsigned_value = 0;

	if (ParseNumberText(text, signed_value))
	{
		if (signed_value < min || (signed_value > 0 && uint64(signed_value) > max))
		{
			out_clamped = true;
			signed_value = signed_value < min ? min : int64(max);
		}

		out_bits = uint64(signed_value);

		return true;
	}

	if (!ParseNumberText(text, unsigned_value))
	{
		const char* begin = text.Data();
		const char* end = begin + text.Size();
		const bool negative = begin != end && *begin == '-';

		if (negative)
		{
			++begin;
		}

		const int base = TakeHexPrefix(begin, end);
		const auto result = std::from_chars(begin, end, unsigned_value, base);

		const bool too_wide = result.ec == std::errc::result_out_of_range;
		const bool below_int64 = result.ec == std::errc() && negative;

		if (result.ptr != end || (!too_wide && !below_int64))
		{
			return false;
		}

		out_clamped = true;
		out_bits = negative ? uint64(min) : max;

		return true;
	}

	if (unsigned_value > max)
	{
		out_clamped = true;
		unsigned_value = max;
	}

	out_bits = unsigned_value;

	return true;
}


inline String ToLowerAscii(StringView text)
{
	String lower;
	lower.Reserve(text.Size());

	for (size_t i = 0; i < text.Size(); ++i)
	{
		const char character = ToLowerAscii(text[i]);
		lower.Append(StringView(&character, 1));
	}

	return lower;
}


inline Array<StringView> SplitWhitespace(StringView text)
{
	Array<StringView> pieces;
	size_t start = 0;

	while (start < text.Size())
	{
		while (start < text.Size() && IsWhitespaceCharacter(text[start]))
		{
			++start;
		}

		size_t end = start;

		while (end < text.Size() && !IsWhitespaceCharacter(text[end]))
		{
			++end;
		}

		if (end > start)
		{
			pieces.PushBack(text.Substring(start, end - start));
		}

		start = end;
	}

	return pieces;
}


inline Array<StringView> SplitCommaList(StringView text)
{
	Array<StringView> parts;
	size_t start = 0;

	for (size_t index = 0; index <= text.Size(); index++)
	{
		if (index < text.Size() && text[index] != ',')
		{
			continue;
		}

		const StringView part = text.Substring(start, index - start).Trimmed();

		if (!part.IsEmpty())
		{
			parts.PushBack(part);
		}

		start = index + 1;
	}

	return parts;
}


inline void AppendWithSeparator(String& list, StringView separator, StringView text)
{
	if (!list.IsEmpty())
	{
		list.Append(separator);
	}

	list.Append(text);
}


inline String JoinWithSpaces(Span<const StringView> texts)
{
	String joined;

	for (const StringView text : texts)
	{
		AppendWithSeparator(joined, " ", text);
	}

	return joined;
}


inline String StripAnsiSequences(StringView line)
{
	String cleaned;
	cleaned.Reserve(line.Size());

	for (size_t index = 0; index < line.Size(); ++index)
	{
		if (line[index] == '\x1b' && index + 1 < line.Size() && line[index + 1] == '[')
		{
			index += 2;

			while (index < line.Size())
			{
				const unsigned char ch = static_cast<unsigned char>(line[index]);

				if (ch >= 0x40 && ch <= 0x7E)
				{
					break;
				}

				++index;
			}

			continue;
		}

		cleaned += line[index];
	}

	return cleaned;
}

} // namespace CR

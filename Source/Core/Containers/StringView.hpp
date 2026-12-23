// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Assert.hpp>
#include <Core/Characters.hpp>
#include <Core/CString.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>

#include <algorithm>
#include <compare>
#include <string_view>

namespace CR {

inline constexpr uint32 kInvalidCodePoint = 0xFFFFFFFF;

class StringView
{
public:
	constexpr StringView() = default;

	constexpr StringView(const char* chars, size_t size) : mpData(chars), mSize(size) {}

	constexpr StringView(const char* chars)
		: mpData(chars == nullptr ? "" : chars), mSize(chars == nullptr ? 0 : CStringLength(chars))
	{
	}

	constexpr StringView(std::string_view view) : mpData(view.data()), mSize(view.size()) {}

	CR_FORCEINLINE constexpr operator std::string_view() const
	{
		return std::string_view(mpData, mSize);
	}

	CR_FORCEINLINE constexpr size_t Size() const
	{
		return mSize;
	}

	CR_FORCEINLINE constexpr bool IsEmpty() const
	{
		return mSize == 0;
	}

	CR_FORCEINLINE constexpr const char* Data() const
	{
		return mpData;
	}

	CR_FORCEINLINE constexpr char operator[](size_t index) const
	{
		CR_ASSERT(index < mSize, "String index out of range");
		return mpData[index];
	}

	CR_FORCEINLINE constexpr const char* begin() const
	{
		return mpData;
	}

	CR_FORCEINLINE constexpr const char* end() const
	{
		return mpData + mSize;
	}

	constexpr StringView Substring(size_t position, size_t count = kInvalidIndex) const
	{
		CR_ASSERT(position <= mSize, "Substring starts past the end");
		return StringView(mpData + position, std::min(count, mSize - position));
	}

	constexpr size_t Find(char ch, size_t start = 0) const
	{
		if (start > mSize || mSize - start < 1)
		{
			return kInvalidIndex;
		}

		for (size_t position = start; position <= mSize - 1; ++position)
		{
			if (MatchesAt(position, ch))
			{
				return position;
			}
		}

		return kInvalidIndex;
	}

	constexpr size_t Find(StringView text, size_t start = 0) const
	{
		if (start > mSize || text.mSize > mSize - start)
		{
			return kInvalidIndex;
		}

		for (size_t position = start; position <= mSize - text.mSize; ++position)
		{
			if (MatchesAt(position, text))
			{
				return position;
			}
		}

		return kInvalidIndex;
	}

	constexpr size_t FindLast(StringView text) const
	{
		if (text.mSize > mSize)
		{
			return kInvalidIndex;
		}

		for (size_t position = mSize - text.mSize + 1; position > 0; --position)
		{
			if (MatchesAt(position - 1, text))
			{
				return position - 1;
			}
		}

		return kInvalidIndex;
	}

	constexpr size_t FindLast(char ch) const
	{
		if (mSize < 1)
		{
			return kInvalidIndex;
		}

		for (size_t position = mSize; position > 0; --position)
		{
			if (MatchesAt(position - 1, ch))
			{
				return position - 1;
			}
		}

		return kInvalidIndex;
	}

	constexpr bool Contains(StringView text) const
	{
		return Find(text) != kInvalidIndex;
	}

	constexpr bool StartsWith(StringView prefix) const
	{
		return prefix.mSize <= mSize && MatchesAt(0, prefix);
	}

	constexpr bool EndsWith(StringView suffix) const
	{
		return suffix.mSize <= mSize && MatchesAt(mSize - suffix.mSize, suffix);
	}

	constexpr StringView Trimmed() const
	{
		size_t first = 0;
		size_t last = mSize;

		while (first < last && IsWhitespaceCharacter(mpData[first]))
		{
			++first;
		}

		while (last > first && IsWhitespaceCharacter(mpData[last - 1]))
		{
			--last;
		}

		return StringView(mpData + first, last - first);
	}

	constexpr size_t CountCodePoints() const
	{
		size_t count = 0;

		for (size_t index = 0; index < mSize; ++index)
		{
			if (!IsUtf8ContinuationByte(mpData[index]))
			{
				++count;
			}
		}

		return count;
	}

	uint32 CharAt(size_t index) const;

	constexpr bool operator==(const StringView& other) const
	{
		return mSize == other.mSize && CompareChars(mpData, other.mpData, mSize) == 0;
	}

	constexpr std::strong_ordering operator<=>(const StringView& other) const
	{
		const int32 order = CompareChars(mpData, other.mpData, std::min(mSize, other.mSize));

		if (order != 0)
		{
			return order <=> 0;
		}

		return mSize <=> other.mSize;
	}

	constexpr uint64 GetHash() const
	{
		return HashBytes(mpData, mSize);
	}

private:
	constexpr bool MatchesAt(size_t position, StringView text) const
	{
		return CompareChars(mpData + position, text.mpData, text.mSize) == 0;
	}

	constexpr bool MatchesAt(size_t position, char ch) const
	{
		return (mpData[position] == ch);
	}

	const char* mpData = "";
	size_t mSize = 0;
};

CR_FORCEINLINE constexpr uint64 HashChars(StringView text, uint64 seed = kHashSeed)
{
	return HashBytes(text.Data(), text.Size(), seed);
}

constexpr bool EqualsIgnoreAsciiCase(StringView left, StringView right)
{
	if (left.Size() != right.Size())
	{
		return false;
	}

	for (size_t i = 0; i < left.Size(); ++i)
	{
		if (ToLowerAscii(left[i]) != ToLowerAscii(right[i]))
		{
			return false;
		}
	}

	return true;
}

constexpr bool ContainsIgnoreAsciiCase(StringView text, StringView part)
{
	if (part.Size() > text.Size())
	{
		return false;
	}

	for (size_t start = 0; start + part.Size() <= text.Size(); ++start)
	{
		if (EqualsIgnoreAsciiCase(StringView(text.Data() + start, part.Size()), part))
		{
			return true;
		}
	}

	return false;
}

constexpr bool EndsWithIgnoreAsciiCase(StringView text, StringView suffix)
{
	if (suffix.Size() > text.Size())
	{
		return false;
	}

	return EqualsIgnoreAsciiCase(StringView(text.Data() + text.Size() - suffix.Size(), suffix.Size()), suffix);
}

size_t GetEditDistanceIgnoreAsciiCase(StringView left, StringView right);

struct TextLookup
{
	CR_FORCEINLINE static StringView Convert(StringView key)
	{
		return key;
	}
};

template <>
struct HashLookup<StringView, const char*> : TextLookup
{
};

template <>
struct HashLookup<StringView, char*> : TextLookup
{
};

template <size_t N>
struct HashLookup<StringView, char[N]> : TextLookup
{
};

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Containers/StringView.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Utf8.hpp>

#include <algorithm>

namespace CR {

uint32 StringView::CharAt(size_t index) const
{
	size_t character_index = 0;

	for (size_t position = 0; position < mSize; ++position)
	{
		if (IsUtf8ContinuationByte(mpData[position]))
		{
			continue;
		}

		if (character_index++ == index)
		{
			uint32 code_point = 0;

			if (!ReadUtf8CodePoint(*this, position, code_point))
			{
				return kInvalidCodePoint;
			}

			return code_point;
		}
	}

	return kInvalidCodePoint;
}

size_t GetEditDistanceIgnoreAsciiCase(StringView left, StringView right)
{
	Array<size_t, DynamicAllocator> row;
	row.Resize(right.Size() + 1);

	for (size_t column = 0; column <= right.Size(); ++column)
	{
		row[column] = column;
	}

	for (size_t line = 1; line <= left.Size(); ++line)
	{
		size_t diagonal = row[0];
		row[0] = line;

		for (size_t column = 1; column <= right.Size(); ++column)
		{
			const size_t above = row[column];
			const size_t cost = ToLowerAscii(left[line - 1]) == ToLowerAscii(right[column - 1]) ? 0 : 1;
			row[column] = std::min({above + 1, row[column - 1] + 1, diagonal + cost});
			diagonal = above;
		}
	}

	return row[right.Size()];
}

} // namespace CR

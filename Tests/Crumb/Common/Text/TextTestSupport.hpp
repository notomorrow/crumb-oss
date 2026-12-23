// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/LineInterner.hpp>
#include <Crumb/Common/Text/TextLines.hpp>

namespace CR::TextTest {


class Random
{
public:
	explicit Random(uint64 seed) : mState(seed) {}

	uint64 Next()
	{
		mState += 0x9E3779B97F4A7C15ull;
		uint64 value = mState;
		value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
		value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;

		return value ^ (value >> 31);
	}

	
	size_t Below(size_t bound)
	{
		return bound == 0 ? 0 : static_cast<size_t>(Next() % bound);
	}

private:
	uint64 mState;
};



inline String ApplyEdits(StringView base, StringView other, const Array<DiffEdit>& edits, bool& out_valid)
{
	LineInterner interner;
	const TextLines base_lines(base, interner, false);
	const TextLines other_lines(other, interner, false);
	String result;
	size_t position = 0;
	size_t other_position = 0;
	out_valid = true;

	for (size_t index = 0; index < edits.Size(); ++index)
	{
		const DiffEdit& edit = edits[index];
		const bool touches_previous = index != 0 && edit.BaseStart == position;

		if (edit.BaseStart < position || touches_previous || (edit.BaseCount == 0 && edit.OtherCount == 0) || edit.BaseStart - position != edit.OtherStart - other_position)
		{
			out_valid = false;
			return String();
		}

		for (; position < edit.BaseStart; ++position)
		{
			result.Append(base_lines.GetLine(position));
		}

		for (size_t line = edit.OtherStart; line < edit.OtherStart + edit.OtherCount; ++line)
		{
			result.Append(other_lines.GetLine(line));
		}

		position = edit.BaseStart + edit.BaseCount;
		other_position = edit.OtherStart + edit.OtherCount;
	}

	for (; position < base_lines.GetCount(); ++position)
	{
		result.Append(base_lines.GetLine(position));
	}

	return result;
}


inline String JoinLines(const Array<String>& lines, bool final_newline)
{
	String text;

	for (size_t index = 0; index < lines.Size(); ++index)
	{
		text.Append(lines[index].View());

		if (index + 1 < lines.Size() || final_newline)
		{
			text.Append('\n');
		}
	}

	return text;
}

} // namespace CR::TextTest

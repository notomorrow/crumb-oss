// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/MergeText.hpp>

#include <Core/Memory/Memory.hpp>
#include <Crumb/Common/Text/LineInterner.hpp>
#include <Crumb/Common/Text/TextLines.hpp>

#include <algorithm>
#include <cstring>

namespace CR {

namespace {

bool RangesOverlap(size_t a_start, size_t a_end, size_t b_start, size_t b_end)
{
	if (a_start == a_end && b_start == b_end)
	{
		return a_start == b_start;
	}

	if (a_start == a_end)
	{
		return b_start < a_start && a_start < b_end;
	}

	if (b_start == b_end)
	{
		return a_start < b_start && b_start < a_end;
	}

	return a_start < b_end && b_start < a_end;
}

bool ComesFirst(const DiffEdit& a, const DiffEdit& b)
{
	if (a.BaseStart != b.BaseStart)
	{
		return a.BaseStart < b.BaseStart;
	}

	return a.BaseCount <= b.BaseCount;
}

int64 GetDeltaAfter(const DiffEdit& edit)
{
	return static_cast<int64>(edit.OtherStart + edit.OtherCount) - static_cast<int64>(edit.BaseStart + edit.BaseCount);
}

String FormatMergedSingle(StringView text, ELineEndings line_endings)
{
	if (ResolveLineEndings(line_endings) == ELineEndings::LF)
	{
		return NormalizeLineEndings(text);
	}

	if (HasCrLf(text))
	{
		const String normalized = NormalizeLineEndings(text);

		return ConvertLineEndings(normalized.View(), ELineEndings::CRLF);
	}

	return ConvertLineEndings(text, ELineEndings::CRLF);
}

class MergeWriter
{
public:
	MergeWriter(String& out, ELineEndings line_endings) : mOut(out), mLineEnding(GetLineEndingText(line_endings)) {}

	void WriteLine(StringView content, bool has_newline)
	{
		if (mbLineOpen)
		{
			mOut.Append(mLineEnding);
		}

		mOut.Append(content);

		if (has_newline)
		{
			mOut.Append(mLineEnding);
		}

		mbLineOpen = !has_newline;
		++mLineCount;
	}

	void WriteLines(const TextLines& lines, size_t start, size_t end)
	{
		if (start >= end)
		{
			return;
		}

		const StringView slice = lines.GetRange(start, end);
		const bool last_has_newline = lines.HasNewline(end - 1);

		if (mLineEnding.Size() == 1 && !HasCrLf(slice))
		{
			if (mbLineOpen)
			{
				mOut.Append(mLineEnding);
			}

			mOut.Append(slice);
			mbLineOpen = !last_has_newline;
			mLineCount += end - start;

			return;
		}

		if (mLineEnding.Size() == 2 && std::memchr(slice.Data(), '\r', slice.Size()) == nullptr)
		{
			if (mbLineOpen)
			{
				mOut.Append(mLineEnding);
			}

			const size_t newlines = (end - start) - (last_has_newline ? 0 : 1);
			char* out = mOut.AppendUninitialized(slice.Size() + newlines);
			size_t cursor = 0;

			while (cursor < slice.Size())
			{
				const void* found = std::memchr(slice.Data() + cursor, '\n', slice.Size() - cursor);

				if (found == nullptr)
				{
					Memory::Copy(out, slice.Data() + cursor, slice.Size() - cursor);
					break;
				}

				const size_t line_feed = static_cast<size_t>(static_cast<const char*>(found) - slice.Data());
				Memory::Copy(out, slice.Data() + cursor, line_feed - cursor);
				out += line_feed - cursor;
				*out++ = '\r';
				*out++ = '\n';
				cursor = line_feed + 1;
			}

			mbLineOpen = !last_has_newline;
			mLineCount += end - start;

			return;
		}

		for (size_t index = start; index < end; ++index)
		{
			WriteLine(lines.GetContent(index), lines.HasNewline(index));
		}
	}

	void WriteMarker(StringView marker, StringView label)
	{
		if (mbLineOpen)
		{
			mOut.Append(mLineEnding);
			mbLineOpen = false;
		}

		mOut.Append(marker);

		if (!label.IsEmpty())
		{
			mOut.Append(' ');
			mOut.Append(label);
		}

		mOut.Append(mLineEnding);
		++mLineCount;
	}

	size_t GetLineCount() const
	{
		return mLineCount;
	}

private:
	String& mOut;
	StringView mLineEnding;
	size_t mLineCount = 0;
	bool mbLineOpen = false;
};

} // namespace

MergeResult MergeText(StringView base, StringView yours, StringView theirs, const MergeSettings& settings)
{
	if (yours == base)
	{
		return MergeResult{FormatMergedSingle(theirs, settings.LineEndings), {}};
	}

	if (theirs == base || yours == theirs)
	{
		return MergeResult{FormatMergedSingle(yours, settings.LineEndings), {}};
	}

	LineInterner interner;
	interner.Reserve((std::max({base.Size(), yours.Size(), theirs.Size()}) / 32) + 16);
	const TextLines base_lines(base, interner, true);
	const TextLines yours_lines(yours, interner, true);
	const TextLines theirs_lines(theirs, interner, true);

	DiffSettings diff_settings = settings.Diff;
	diff_settings.bIgnoreLineEndingStyle = true;

	const Array<DiffEdit> yours_edits =
		DiffLines(base_lines.GetIds(), yours_lines.GetIds(), interner.GetCount(), diff_settings);
	const Array<DiffEdit> theirs_edits =
		DiffLines(base_lines.GetIds(), theirs_lines.GetIds(), interner.GetCount(), diff_settings);

	MergeResult result;
	result.Text.Reserve(std::max(yours.Size(), theirs.Size()) + 64);

	MergeWriter writer(result.Text, settings.LineEndings);
	size_t base_position = 0;
	size_t yours_index = 0;
	size_t theirs_index = 0;
	int64 yours_delta = 0;
	int64 theirs_delta = 0;

	while (yours_index < yours_edits.Size() || theirs_index < theirs_edits.Size())
	{
		const size_t yours_first = yours_index;
		const size_t theirs_first = theirs_index;
		const bool seed_is_yours = theirs_index == theirs_edits.Size() ||
		                           (yours_index < yours_edits.Size() && ComesFirst(yours_edits[yours_index], theirs_edits[theirs_index]));
		const DiffEdit& seed = seed_is_yours ? yours_edits[yours_index++] : theirs_edits[theirs_index++];
		const size_t low = seed.BaseStart;
		size_t high = seed.BaseStart + seed.BaseCount;
		bool grew = true;

		while (grew)
		{
			grew = false;

			while (yours_index < yours_edits.Size())
			{
				const DiffEdit& edit = yours_edits[yours_index];

				if (!RangesOverlap(low, high, edit.BaseStart, edit.BaseStart + edit.BaseCount))
				{
					break;
				}

				high = std::max(high, edit.BaseStart + edit.BaseCount);
				++yours_index;
				grew = true;
			}

			while (theirs_index < theirs_edits.Size())
			{
				const DiffEdit& edit = theirs_edits[theirs_index];

				if (!RangesOverlap(low, high, edit.BaseStart, edit.BaseStart + edit.BaseCount))
				{
					break;
				}

				high = std::max(high, edit.BaseStart + edit.BaseCount);
				++theirs_index;
				grew = true;
			}
		}

		const int64 yours_delta_after =
			yours_index > yours_first ? GetDeltaAfter(yours_edits[yours_index - 1]) : yours_delta;
		const int64 theirs_delta_after =
			theirs_index > theirs_first ? GetDeltaAfter(theirs_edits[theirs_index - 1]) : theirs_delta;
		const size_t yours_start = static_cast<size_t>(static_cast<int64>(low) + yours_delta);
		const size_t yours_end = static_cast<size_t>(static_cast<int64>(high) + yours_delta_after);
		const size_t theirs_start = static_cast<size_t>(static_cast<int64>(low) + theirs_delta);
		const size_t theirs_end = static_cast<size_t>(static_cast<int64>(high) + theirs_delta_after);

		writer.WriteLines(base_lines, base_position, low);

		if (theirs_index == theirs_first)
		{
			writer.WriteLines(yours_lines, yours_start, yours_end);
		}
		else if (yours_index == yours_first)
		{
			writer.WriteLines(theirs_lines, theirs_start, theirs_end);
		}
		else if (yours_lines.GetIds().Slice(yours_start, yours_end - yours_start).ContentEquals(theirs_lines.GetIds().Slice(theirs_start, theirs_end - theirs_start)))
		{
			writer.WriteLines(yours_lines, yours_start, yours_end);
		}
		else
		{
			MergeConflict conflict;
			conflict.BaseStart = low;
			conflict.BaseCount = high - low;
			conflict.YoursStart = yours_start;
			conflict.YoursCount = yours_end - yours_start;
			conflict.TheirsStart = theirs_start;
			conflict.TheirsCount = theirs_end - theirs_start;
			conflict.MergedStart = writer.GetLineCount();

			writer.WriteMarker("<<<<<<< yours", settings.YoursLabel);
			writer.WriteLines(yours_lines, yours_start, yours_end);
			writer.WriteMarker("||||||| base", settings.BaseLabel);
			writer.WriteLines(base_lines, low, high);
			writer.WriteMarker("=======", StringView());
			writer.WriteLines(theirs_lines, theirs_start, theirs_end);
			writer.WriteMarker(">>>>>>> theirs", settings.TheirsLabel);

			conflict.MergedCount = writer.GetLineCount() - conflict.MergedStart;
			result.Conflicts.PushBack(conflict);
		}

		base_position = high;
		yours_delta = yours_delta_after;
		theirs_delta = theirs_delta_after;
	}

	writer.WriteLines(base_lines, base_position, base_lines.GetCount());

	return result;
}

} // namespace CR

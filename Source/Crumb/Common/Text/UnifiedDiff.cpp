// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/UnifiedDiff.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>

#include <algorithm>
#include <cstring>

namespace CR {

namespace {

Array<size_t> FindLineStarts(StringView text)
{
	Array<size_t> starts;
	starts.Reserve(text.Size() / 32 + 2);
	size_t start = 0;

	while (start < text.Size())
	{
		starts.PushBack(start);

		const void* found = std::memchr(text.Data() + start, '\n', text.Size() - start);
		start = found == nullptr ? text.Size() : static_cast<size_t>(static_cast<const char*>(found) - text.Data()) + 1;
	}

	starts.PushBack(text.Size());

	return starts;
}

void AppendHunkLine(String& out, char marker, StringView text, const Array<size_t>& starts, size_t index)
{
	const StringView line = text.Substring(starts[index], starts[index + 1] - starts[index]);

	out.Append(marker);
	out.Append(line);

	if (line.IsEmpty() || line[line.Size() - 1] != '\n')
	{
		out.Append("\n\\ No newline at end of file\n");
	}
}

void AppendRange(String& out, size_t start, size_t count)
{
	if (count == 1)
	{
		FormatTo(out, "{}", start + 1);
	}
	else if (count == 0)
	{
		FormatTo(out, "{},0", start);
	}
	else
	{
		FormatTo(out, "{},{}", start + 1, count);
	}
}

} // namespace

String FormatUnifiedDiff(StringView base, StringView other, Span<const DiffEdit> edits, const UnifiedDiffSettings& settings)
{
	String out;

	if (edits.IsEmpty())
	{
		return out;
	}

	const Array<size_t> base_starts = FindLineStarts(base);
	const Array<size_t> other_starts = FindLineStarts(other);
	const size_t base_count = base_starts.Size() - 1;
	const size_t context = std::min(settings.ContextLines, base_count);

	size_t estimated = settings.BaseLabel.Size() + settings.OtherLabel.Size() + 16 + edits.Size() * 64;

	for (const DiffEdit& edit : edits)
	{
		estimated += (edit.BaseCount + edit.OtherCount + context * 2) * 48;
	}

	out.Reserve(estimated);

	out.Append("--- ");
	out.Append(settings.BaseLabel);
	out.Append("\n+++ ");
	out.Append(settings.OtherLabel);
	out.Append('\n');

	size_t first = 0;

	while (first < edits.Size())
	{
		size_t last = first;

		while (last + 1 < edits.Size())
		{
			const size_t gap = edits[last + 1].BaseStart - (edits[last].BaseStart + edits[last].BaseCount);

			if (gap > context && gap - context > context)
			{
				break;
			}

			++last;
		}

		const DiffEdit& first_edit = edits[first];
		const DiffEdit& last_edit = edits[last];
		const size_t lead = std::min(context, first_edit.BaseStart);
		const size_t base_start = first_edit.BaseStart - lead;
		const size_t other_start = first_edit.OtherStart - lead;
		const size_t last_base_end = last_edit.BaseStart + last_edit.BaseCount;
		const size_t trail = std::min(context, base_count - last_base_end);
		const size_t base_end = last_base_end + trail;
		const size_t other_end = last_edit.OtherStart + last_edit.OtherCount + trail;

		out.Append("@@ -");
		AppendRange(out, base_start, base_end - base_start);
		out.Append(" +");
		AppendRange(out, other_start, other_end - other_start);
		out.Append(" @@\n");

		size_t position = base_start;

		for (size_t index = first; index <= last; ++index)
		{
			const DiffEdit& edit = edits[index];

			for (; position < edit.BaseStart; ++position)
			{
				AppendHunkLine(out, ' ', base, base_starts, position);
			}

			for (size_t line = edit.BaseStart; line < edit.BaseStart + edit.BaseCount; ++line)
			{
				AppendHunkLine(out, '-', base, base_starts, line);
			}

			for (size_t line = edit.OtherStart; line < edit.OtherStart + edit.OtherCount; ++line)
			{
				AppendHunkLine(out, '+', other, other_starts, line);
			}

			position = edit.BaseStart + edit.BaseCount;
		}

		for (; position < base_end; ++position)
		{
			AppendHunkLine(out, ' ', base, base_starts, position);
		}

		first = last + 1;
	}

	return out;
}

} // namespace CR

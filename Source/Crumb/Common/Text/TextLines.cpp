// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/TextLines.hpp>

#include <Crumb/Common/Text/LineInterner.hpp>

#include <cstring>

namespace CR {

TextLines::TextLines(StringView text, LineInterner& interner, bool ignore_carriage_returns)
	: mText(text), mbIgnoreCarriageReturns(ignore_carriage_returns)
{
	const size_t estimated = text.IsEmpty() ? 0 : (text.Size() / 32) + 16;
	mStarts.Reserve(estimated + 1);
	mIds.Reserve(estimated);

	size_t start = 0;

	while (start < text.Size())
	{
		const void* found = std::memchr(text.Data() + start, '\n', text.Size() - start);
		const bool has_newline = found != nullptr;
		const size_t line_end =
			has_newline ? static_cast<size_t>(static_cast<const char*>(found) - text.Data()) : text.Size();
		size_t content_end = line_end;

		if (has_newline && mbIgnoreCarriageReturns && content_end > start && text[content_end - 1] == '\r')
		{
			--content_end;
		}

		mStarts.PushBack(start);
		mIds.PushBack(interner.Intern(text.Substring(start, content_end - start), has_newline));
		start = has_newline ? line_end + 1 : text.Size();
	}

	mStarts.PushBack(text.Size());
}

StringView TextLines::GetLine(size_t index) const
{
	return mText.Substring(mStarts[index], mStarts[index + 1] - mStarts[index]);
}

StringView TextLines::GetContent(size_t index) const
{
	StringView line = GetLine(index);

	if (line.IsEmpty() || line[line.Size() - 1] != '\n')
	{
		return line;
	}

	size_t size = line.Size() - 1;

	if (mbIgnoreCarriageReturns && size != 0 && line[size - 1] == '\r')
	{
		--size;
	}

	return line.Substring(0, size);
}

bool TextLines::HasNewline(size_t index) const
{
	const StringView line = GetLine(index);

	return !line.IsEmpty() && line[line.Size() - 1] == '\n';
}

} // namespace CR

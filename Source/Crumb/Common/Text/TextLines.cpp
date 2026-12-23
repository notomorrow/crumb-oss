// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/TextLines.hpp>

#include <Crumb/Common/Text/LineInterner.hpp>

#include <cstring>

namespace CR {

namespace {

size_t CountLines(StringView text)
{
	size_t count = 0;
	const char* cursor = text.Data();
	const char* end = text.Data() + text.Size();

	while (cursor < end)
	{
		const void* found = std::memchr(cursor, '\n', static_cast<size_t>(end - cursor));

		if (found == nullptr)
		{
			return count + 1;
		}

		++count;
		cursor = static_cast<const char*>(found) + 1;
	}

	return count;
}

} // namespace

TextLines::TextLines(StringView text, LineInterner& interner, bool ignore_carriage_returns)
	: mText(text), mbIgnoreCarriageReturns(ignore_carriage_returns)
{
	const size_t count = CountLines(text);
	mStarts.Reserve(count + 1);
	mIds.Reserve(count);

	size_t start = 0;

	while (start < text.Size())
	{
		const void* found = std::memchr(text.Data() + start, '\n', text.Size() - start);
		const size_t end = found == nullptr ? text.Size() : static_cast<size_t>(static_cast<const char*>(found) - text.Data()) + 1;

		mStarts.PushBack(start);
		mIds.PushBack(0);
		start = end;
	}

	mStarts.PushBack(text.Size());

	for (size_t index = 0; index < mIds.Size(); ++index)
	{
		mIds[index] = interner.Intern(GetContent(index), HasNewline(index));
	}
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

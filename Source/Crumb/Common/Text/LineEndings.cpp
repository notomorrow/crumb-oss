// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Text/LineEndings.hpp>

#include <Core/Memory/Memory.hpp>

#include <cstring>

namespace CR {

namespace {

size_t FindByte(StringView text, char ch, size_t start)
{
	if (start >= text.Size())
	{
		return kInvalidIndex;
	}

	const void* found = std::memchr(text.Data() + start, ch, text.Size() - start);

	if (found == nullptr)
	{
		return kInvalidIndex;
	}

	return static_cast<size_t>(static_cast<const char*>(found) - text.Data());
}

size_t FindCrLf(StringView text, size_t start)
{
	size_t carriage_return = FindByte(text, '\r', start);

	while (carriage_return != kInvalidIndex)
	{
		if (carriage_return + 1 < text.Size() && text[carriage_return + 1] == '\n')
		{
			return carriage_return;
		}

		carriage_return = FindByte(text, '\r', carriage_return + 1);
	}

	return kInvalidIndex;
}

size_t CopyNormalized(StringView text, char* out)
{
	size_t written = 0;
	size_t start = 0;
	size_t pair = FindCrLf(text, 0);

	while (pair != kInvalidIndex)
	{
		Memory::Move(out + written, text.Data() + start, pair - start);
		written += pair - start;
		start = pair + 1;
		pair = FindCrLf(text, start);
	}

	Memory::Move(out + written, text.Data() + start, text.Size() - start);

	return written + text.Size() - start;
}

} // namespace

ELineEndings ResolveLineEndings(ELineEndings line_endings)
{
	if (line_endings != ELineEndings::Native)
	{
		return line_endings;
	}

#if CR_PLATFORM_WINDOWS
	return ELineEndings::CRLF;
#else
	return ELineEndings::LF;
#endif
}

StringView GetLineEndingText(ELineEndings line_endings)
{
	return ResolveLineEndings(line_endings) == ELineEndings::CRLF ? StringView("\r\n") : StringView("\n");
}

bool HasCrLf(StringView text)
{
	return FindCrLf(text, 0) != kInvalidIndex;
}

String NormalizeLineEndings(StringView text)
{
	const size_t first_pair = FindCrLf(text, 0);

	if (first_pair == kInvalidIndex)
	{
		return String(text);
	}

	String result;
	char* out = result.AppendUninitialized(text.Size());
	const size_t written = CopyNormalized(text, out);
	result.Truncate(written);

	return result;
}

void NormalizeLineEndingsInPlace(String& text)
{
	if (!HasCrLf(text.View()))
	{
		return;
	}

	const size_t written = CopyNormalized(text.View(), text.Data());
	text.Truncate(written);
}

String ConvertLineEndings(StringView text, ELineEndings line_endings)
{
	if (ResolveLineEndings(line_endings) == ELineEndings::LF)
	{
		return String(text);
	}

	size_t line_feeds = 0;
	size_t line_feed = FindByte(text, '\n', 0);

	while (line_feed != kInvalidIndex)
	{
		++line_feeds;
		line_feed = FindByte(text, '\n', line_feed + 1);
	}

	String result;

	if (text.IsEmpty())
	{
		return result;
	}

	char* out = result.AppendUninitialized(text.Size() + line_feeds);
	size_t start = 0;
	line_feed = FindByte(text, '\n', 0);

	while (line_feed != kInvalidIndex)
	{
		Memory::Copy(out, text.Data() + start, line_feed - start);
		out += line_feed - start;
		*out++ = '\r';
		*out++ = '\n';
		start = line_feed + 1;
		line_feed = FindByte(text, '\n', start);
	}

	Memory::Copy(out, text.Data() + start, text.Size() - start);

	return result;
}

} // namespace CR

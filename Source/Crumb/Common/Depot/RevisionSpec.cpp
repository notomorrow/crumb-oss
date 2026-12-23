// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/RevisionSpec.hpp>

#include <Core/Characters.hpp>
#include <Core/Format.hpp>

#include <charconv>
#include <limits>

namespace CR {

namespace {

bool ParseDecimal(StringView text, uint64& out_value)
{
	if (text.IsEmpty())
	{
		return false;
	}

	for (const char character : text)
	{
		if (character < '0' || character > '9')
		{
			return false;
		}
	}

	const auto result = std::from_chars(text.Data(), text.Data() + text.Size(), out_value, 10);

	return result.ec == std::errc() && result.ptr == text.Data() + text.Size();
}

size_t FindLastSegmentStart(StringView text)
{
	for (size_t index = text.Size(); index > 0; --index)
	{
		if (text[index - 1] == '/' || text[index - 1] == '\\')
		{
			return index;
		}
	}

	return 0;
}

Result<RevisionSelector> ParseAtSelector(StringView whole, StringView text)
{
	uint64 number = 0;

	if (!text.IsEmpty() && (text[0] == 'p' || text[0] == 'P'))
	{
		if (!ParseDecimal(text.Substring(1), number) || number == 0)
		{
			return CR_MAKE_ERROR("'{}' names a pending change as @p and a number from 1, as in @p31", whole);
		}

		return RevisionSelector(RevisionShelf{static_cast<PendingChangeId>(number)});
	}

	if (!ParseDecimal(text, number))
	{
		return CR_MAKE_ERROR("'{}' needs a change number after @, as in @1204, or a pending change, as in @p31", whole);
	}

	return RevisionSelector(RevisionAtChange{static_cast<ChangeId>(number)});
}

Result<RevisionSelector> ParseHashSelector(StringView whole, StringView text)
{
	if (EqualsIgnoreAsciiCase(text, "head"))
	{
		return RevisionSelector(RevisionHead{});
	}

	if (EqualsIgnoreAsciiCase(text, "have"))
	{
		return RevisionSelector(RevisionHave{});
	}

	if (EqualsIgnoreAsciiCase(text, "none"))
	{
		return RevisionSelector(RevisionNone{});
	}

	uint64 number = 0;

	if (!ParseDecimal(text, number) || number == 0 || number > std::numeric_limits<uint32>::max())
	{
		return CR_MAKE_ERROR("'{}' needs a revision number from 1, head, have or none after #", whole);
	}

	return RevisionSelector(RevisionNumber{static_cast<uint32>(number)});
}

} // namespace

Result<RevisionSpec> RevisionSpec::Parse(StringView text)
{
	const size_t name_start = FindLastSegmentStart(text);
	const size_t at = text.Find('@', name_start);
	const size_t hash = text.Find('#', name_start);
	RevisionSpec spec;

	if (at == kInvalidIndex && hash == kInvalidIndex)
	{
		if (text.IsEmpty())
		{
			return CR_MAKE_ERROR("A revision specifier can't be empty");
		}

		spec.Path = text;

		return spec;
	}

	const size_t split = at < hash ? at : hash;
	const StringView selector = text.Substring(split + 1);

	if (selector.Find('@') != kInvalidIndex || selector.Find('#') != kInvalidIndex)
	{
		return CR_MAKE_ERROR("'{}' has more than one revision specifier, and a path takes one @ or #", text);
	}

	spec.Path = text.Substring(0, split);

	if (split == at)
	{
		CR_TRY_ASSIGN(spec.Revision, ParseAtSelector(text, selector));
	}
	else
	{
		if (spec.Path.IsEmpty())
		{
			return CR_MAKE_ERROR("'{}' needs a file before #, and only @ forms stand alone", text);
		}

		CR_TRY_ASSIGN(spec.Revision, ParseHashSelector(text, selector));
	}

	return spec;
}

String RevisionSpec::ToString() const
{
	String text(Path.View());

	if (const RevisionAtChange* at = Revision.TryGet<RevisionAtChange>())
	{
		FormatTo(text, "@{}", at->Change);
	}
	else if (const RevisionNumber* number = Revision.TryGet<RevisionNumber>())
	{
		FormatTo(text, "#{}", number->Number);
	}
	else if (Revision.Is<RevisionHead>())
	{
		text.Append("#head");
	}
	else if (Revision.Is<RevisionHave>())
	{
		text.Append("#have");
	}
	else if (Revision.Is<RevisionNone>())
	{
		text.Append("#none");
	}
	else if (const RevisionShelf* shelf = Revision.TryGet<RevisionShelf>())
	{
		FormatTo(text, "@{}", shelf->Change);
	}

	return text;
}

} // namespace CR

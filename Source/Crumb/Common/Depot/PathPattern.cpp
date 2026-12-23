// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/PathPattern.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/Memory/Memory.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <utility>

namespace CR {

namespace {

constexpr char kStarToken = '\x01';
constexpr char kEllipsisToken = '\x02';
constexpr StringView kEllipsis = "...";

constexpr size_t kInlineRowSize = 512;

String WithoutWildcards(StringView segment)
{
	String plain;
	size_t index = 0;

	while (index < segment.Size())
	{
		if (segment.Substring(index).StartsWith(kEllipsis))
		{
			plain.PushBack('x');
			index += kEllipsis.Size();
		}
		else if (segment[index] == '*')
		{
			plain.PushBack('x');
			++index;
		}
		else
		{
			plain.PushBack(segment[index]);
			++index;
		}
	}

	return plain;
}

String Compile(StringView text)
{
	const String folded = FoldPathCase(text);
	const StringView view = folded.View();
	String compiled;
	compiled.Reserve(view.Size());
	size_t index = 0;

	while (index < view.Size())
	{
		if (view.Substring(index).StartsWith(kEllipsis))
		{
			compiled.PushBack(kEllipsisToken);
			index += kEllipsis.Size();
		}
		else if (view[index] == '*')
		{
			compiled.PushBack(kStarToken);
			++index;
		}
		else
		{
			compiled.PushBack(view[index]);
			++index;
		}
	}

	return compiled;
}

} // namespace

Result<PathPattern> PathPattern::Parse(StringView text)
{
	if (text.Size() > kMaxDepotPathSize)
	{
		return CR_MAKE_ERROR("A path pattern is {} bytes, more than the {} allowed", text.Size(), kMaxDepotPathSize);
	}

	if (text.IsEmpty())
	{
		return CR_MAKE_ERROR("A path pattern can't be empty");
	}

	const bool is_depot = text.StartsWith("//");
	const StringView body = is_depot ? text.Substring(2) : text;
	size_t start = 0;

	for (;;)
	{
		const size_t slash = body.Find('/', start);
		const StringView segment = body.Substring(start, slash == kInvalidIndex ? kInvalidIndex : slash - start);
		const String plain = WithoutWildcards(segment);
		Result<> valid = ValidatePathSegment(plain.View());

		if (segment.IsEmpty() || segment == "." || segment == ".." || !valid)
		{
			return CR_MAKE_ERROR(
				"The path pattern '{}' has the segment '{}', which isn't a path segment with * or ... in it",
				text,
				segment);
		}

		if (slash == kInvalidIndex)
		{
			break;
		}

		start = slash + 1;
	}

	PathPattern pattern;
	pattern.mText = text;
	pattern.mCompiled = Compile(text);
	pattern.mbDepot = is_depot;

	const StringView compiled = pattern.mCompiled.View();

	for (size_t index = 0; index < compiled.Size(); ++index)
	{
		if (compiled[index] == kStarToken || compiled[index] == kEllipsisToken)
		{
			if (pattern.mFirstWildcard == kInvalidIndex)
			{
				pattern.mFirstWildcard = index;
			}

			pattern.mLastWildcard = index;
		}
	}

	return pattern;
}

bool PathPattern::Matches(StringView path) const
{
	const String folded = FoldPathCase(path);

	return MatchesFolded(folded.View());
}

bool PathPattern::Matches(const DepotPath& path) const
{
	return MatchesFolded(mbDepot ? path.Folded() : path.FoldedStreamPath());
}

bool PathPattern::MatchesFolded(StringView folded_path) const
{
	const StringView pattern = mCompiled.View();

	if (mFirstWildcard == kInvalidIndex)
	{
		return folded_path == pattern;
	}

	const size_t prefix_size = mFirstWildcard;
	const size_t suffix_start = mLastWildcard + 1;
	const size_t suffix_size = pattern.Size() - suffix_start;

	if (folded_path.Size() < prefix_size + suffix_size)
	{
		return false;
	}

	if (prefix_size > 0 && !folded_path.StartsWith(pattern.Substring(0, prefix_size)))
	{
		return false;
	}

	if (suffix_size > 0 && !folded_path.EndsWith(pattern.Substring(suffix_start, suffix_size)))
	{
		return false;
	}

	const StringView middle_path = folded_path.Substring(prefix_size, folded_path.Size() - prefix_size - suffix_size);

	if (mFirstWildcard == mLastWildcard)
	{
		if (pattern[mFirstWildcard] == kEllipsisToken)
		{
			return true;
		}

		return middle_path.Find('/') == kInvalidIndex;
	}

	const StringView middle_pattern = pattern.Substring(mFirstWildcard, mLastWildcard - mFirstWildcard + 1);
	const size_t size = middle_path.Size();
	uint8 inline_rows[2][kInlineRowSize];
	Array<uint8> long_rows;
	uint8* previous = inline_rows[0];
	uint8* current = inline_rows[1];

	if (size + 1 > kInlineRowSize)
	{
		long_rows.Resize((size + 1) * 2, 0);
		previous = long_rows.Data();
		current = long_rows.Data() + size + 1;
	}

	Memory::Fill(previous, 0, size + 1);
	previous[0] = 1;

	for (const char token : middle_pattern)
	{
		const bool is_star = token == kStarToken;
		const bool is_ellipsis = token == kEllipsisToken;
		current[0] = (is_star || is_ellipsis) && previous[0] != 0;

		for (size_t index = 1; index <= size; ++index)
		{
			const char character = middle_path[index - 1];

			if (is_ellipsis)
			{
				current[index] = previous[index] != 0 || current[index - 1] != 0;
			}
			else if (is_star)
			{
				current[index] = previous[index] != 0 || (current[index - 1] != 0 && character != '/');
			}
			else
			{
				current[index] = previous[index - 1] != 0 && character == token;
			}
		}

		std::swap(previous, current);
	}

	return previous[size] != 0;
}

} // namespace CR

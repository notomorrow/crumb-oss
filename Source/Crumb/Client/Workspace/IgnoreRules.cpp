// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/IgnoreRules.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <utility>

namespace CR {

namespace {

StringView TrimSpaces(StringView text)
{
	size_t start = 0;
	size_t end = text.Size();

	while (start < end && (text[start] == ' ' || text[start] == '\t' || text[start] == '\r'))
	{
		++start;
	}

	while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r'))
	{
		--end;
	}

	return text.Substring(start, end - start);
}

bool IsStateFolder(StringView folded_path)
{
	const StringView name = Workspace::kStateFolderName;

	return folded_path.StartsWith(name) && (folded_path.Size() == name.Size() || folded_path[name.Size()] == '/');
}

bool MatchesAnyName(const PathPattern& pattern, StringView folded_path)
{
	size_t start = 0;

	for (;;)
	{
		const size_t slash = folded_path.Find('/', start);
		const StringView name =
			folded_path.Substring(start, slash == kInvalidIndex ? kInvalidIndex : slash - start);

		if (pattern.MatchesFolded(name))
		{
			return true;
		}

		if (slash == kInvalidIndex)
		{
			return false;
		}

		start = slash + 1;
	}
}

bool MatchesPathOrFolder(const PathPattern& pattern, StringView folded_path)
{
	size_t slash = folded_path.Find('/');

	while (slash != kInvalidIndex)
	{
		if (pattern.MatchesFolded(folded_path.Substring(0, slash)))
		{
			return true;
		}

		slash = folded_path.Find('/', slash + 1);
	}

	return pattern.MatchesFolded(folded_path);
}

bool MatchesRule(const IgnoreRule& rule, StringView folded_path)
{
	return rule.bAnyFolder ? MatchesAnyName(rule.Pattern, folded_path) : MatchesPathOrFolder(rule.Pattern, folded_path);
}

bool MightMatchUnder(const IgnoreRule& rule, StringView folded_folder)
{
	if (rule.bAnyFolder || !rule.Pattern.IsExact())
	{
		return true;
	}

	const StringView path = rule.Pattern.FoldedExactPath();

	return path.Size() > folded_folder.Size() && path.StartsWith(folded_folder) && path[folded_folder.Size()] == '/';
}

} // namespace

Result<IgnoreRules> IgnoreRules::Parse(StringView text, StringView file_name)
{
	IgnoreRules rules;
	size_t start = 0;
	int32 line_number = 1;

	while (start <= text.Size())
	{
		const size_t newline = text.Find('\n', start);
		const StringView line = text.Substring(start, newline == kInvalidIndex ? kInvalidIndex : newline - start);
		Result<> added = rules.AddLine(line);

		if (!added)
		{
			return CR_MAKE_ERROR("{}:{}: error: {}", file_name, line_number, added.error().Message());
		}

		if (newline == kInvalidIndex)
		{
			break;
		}

		start = newline + 1;
		++line_number;
	}

	return rules;
}

Result<IgnoreRules> IgnoreRules::Load(StringView path)
{
	if (!FileExists(path))
	{
		return IgnoreRules();
	}

	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(path));

	return Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), path);
}

Result<> IgnoreRules::AddLine(StringView line)
{
	StringView text = TrimSpaces(line);

	if (text.IsEmpty() || text.StartsWith("#"))
	{
		return {};
	}

	IgnoreRule rule;

	if (text.StartsWith("!"))
	{
		rule.bNegated = true;
		text = TrimSpaces(text.Substring(1));
	}

	const bool anchored = text.StartsWith("/");

	while (text.StartsWith("/"))
	{
		text = text.Substring(1);
	}

	String pattern = text;

	while (pattern.View().EndsWith("/"))
	{
		pattern.Truncate(pattern.Size() - 1);
	}

	rule.bAnyFolder = !anchored && pattern.View().Find('/') == kInvalidIndex;

	if (pattern.IsEmpty())
	{
		return CR_MAKE_ERROR("'{}' has no pattern", line);
	}

	Result<PathPattern> parsed = PathPattern::Parse(pattern.View());

	if (!parsed)
	{
		return Error(String(parsed.error().Message()));
	}

	rule.Pattern = std::move(*parsed);
	mRules.PushBack(std::move(rule));

	return {};
}

bool IgnoreRules::IsIgnored(StringView stream_path) const
{
	const String folded = FoldPathCase(stream_path);

	return IsIgnoredFolded(folded.View());
}

bool IgnoreRules::IsIgnoredFolded(StringView folded_path) const
{
	if (IsStateFolder(folded_path))
	{
		return true;
	}

	for (size_t index = mRules.Size(); index > 0; --index)
	{
		const IgnoreRule& rule = mRules[index - 1];

		if (MatchesRule(rule, folded_path))
		{
			return !rule.bNegated;
		}
	}

	return false;
}

bool IgnoreRules::IgnoresFolderFolded(StringView folded_folder) const
{
	if (IsStateFolder(folded_folder))
	{
		return true;
	}

	for (size_t index = mRules.Size(); index > 0; --index)
	{
		const IgnoreRule& rule = mRules[index - 1];

		if (MatchesRule(rule, folded_folder))
		{
			return !rule.bNegated;
		}

		if (rule.bNegated && MightMatchUnder(rule, folded_folder))
		{
			return false;
		}
	}

	return false;
}

} // namespace CR

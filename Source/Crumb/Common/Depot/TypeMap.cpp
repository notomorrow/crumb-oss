// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/TypeMap.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <utility>

namespace CR {

Result<> TypeMap::AddRow(StringView pattern, StringView type)
{
	Result<PathPattern> parsed_pattern = PathPattern::Parse(pattern);

	if (!parsed_pattern)
	{
		return CR_MAKE_ERROR("The type map row for '{}' is refused: {}", pattern, parsed_pattern.error().Message());
	}

	Result<FileType> parsed_type = FileType::Parse(type);

	if (!parsed_type)
	{
		return CR_MAKE_ERROR("The type map row for '{}' is refused: {}", pattern, parsed_type.error().Message());
	}

	return AddRow(std::move(*parsed_pattern), *parsed_type);
}

Result<> TypeMap::AddRow(PathPattern pattern, FileType type)
{
	if (!pattern.IsDepotPattern())
	{
		return CR_MAKE_ERROR(
			"The type map row for '{}' is refused: its pattern must start with //, as in //.../*.level",
			pattern.View());
	}

	mRows.PushBack(TypeMapRow{std::move(pattern), type});

	return {};
}

Optional<FileType> TypeMap::Find(const DepotPath& path) const
{
	for (size_t index = mRows.Size(); index > 0; --index)
	{
		const TypeMapRow& row = mRows[index - 1];

		if (row.Pattern.MatchesFolded(path.Folded()))
		{
			return row.Type;
		}
	}

	return {};
}

} // namespace CR

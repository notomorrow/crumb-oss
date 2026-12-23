// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/Permissions.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <utility>

namespace CR {

namespace {

constexpr StringView kAllUsersSubject = "*";
constexpr StringView kAllDepotPaths = "//...";

bool SubjectMatchesFolded(const PermissionRow& row, StringView folded_user)
{
	if (row.bIsGroup)
	{
		return false;
	}

	return row.Subject.View() == kAllUsersSubject || row.FoldedSubject.View() == folded_user;
}

} // namespace

Result<EPermissionLevel> ParsePermissionLevel(StringView text)
{
	if (EqualsIgnoreAsciiCase(text, "None"))
	{
		return EPermissionLevel::None;
	}

	if (EqualsIgnoreAsciiCase(text, "Read"))
	{
		return EPermissionLevel::Read;
	}

	if (EqualsIgnoreAsciiCase(text, "Write"))
	{
		return EPermissionLevel::Write;
	}

	if (EqualsIgnoreAsciiCase(text, "Admin"))
	{
		return EPermissionLevel::Admin;
	}

	return CR_MAKE_ERROR("The permission level '{}' is unknown; use None, Read, Write or Admin", text);
}

StringView FormatPermissionLevel(EPermissionLevel level)
{
	switch (level)
	{
	case EPermissionLevel::None:
		return "None";
	case EPermissionLevel::Read:
		return "Read";
	case EPermissionLevel::Write:
		return "Write";
	case EPermissionLevel::Admin:
		return "Admin";
	}

	return "None";
}

Result<> PermissionsTable::AddRow(StringView subject, bool is_group, StringView level, StringView pattern)
{
	Result<EPermissionLevel> parsed_level = ParsePermissionLevel(level);

	if (!parsed_level.has_value())
	{
		return CR_MAKE_ERROR("The permission row for '{}' is refused: {}", subject, parsed_level.error().Message());
	}

	return AddRow(subject, is_group, *parsed_level, pattern);
}

Result<> PermissionsTable::AddRow(StringView subject, bool is_group, EPermissionLevel level, StringView pattern)
{
	Result<PathPattern> parsed_pattern = PathPattern::Parse(pattern);

	if (!parsed_pattern.has_value())
	{
		return CR_MAKE_ERROR("The permission row for '{}' is refused: {}", pattern, parsed_pattern.error().Message());
	}

	return AddRow(subject, is_group, level, std::move(*parsed_pattern));
}

Result<> PermissionsTable::AddRow(StringView subject, bool is_group, EPermissionLevel level, PathPattern pattern)
{
	if (subject.IsEmpty())
	{
		return CR_MAKE_ERROR("A permission row needs a user or group name");
	}

	if (is_group || subject != kAllUsersSubject)
	{
		if (Result<> valid = ValidatePathSegment(subject); !valid.has_value())
		{
			return CR_MAKE_ERROR(
				"The permission subject '{}' is refused: {}",
				subject,
				valid.error().Message());
		}
	}

	if (static_cast<uint8>(level) > static_cast<uint8>(EPermissionLevel::Admin))
	{
		return CR_MAKE_ERROR("The permission level {} is unknown", static_cast<uint32>(level));
	}

	if (!pattern.IsDepotPattern())
	{
		return CR_MAKE_ERROR(
			"The permission row for '{}' is refused: its pattern must start with //, as in //Game/Main/...",
			pattern.View());
	}

	PermissionRow& row = mRows.EmplaceBack();
	row.Subject = String(subject);
	row.FoldedSubject = FoldPathCase(subject);
	row.bIsGroup = is_group;
	row.Level = level;
	row.Pattern = std::move(pattern);

	return {};
}

EPermissionLevel PermissionsTable::GetLevel(StringView user_name, StringView depot_path) const
{
	return GetLevelFolded(FoldPathCase(user_name).View(), FoldPathCase(depot_path).View());
}

EPermissionLevel PermissionsTable::GetLevel(StringView user_name, const DepotPath& path) const
{
	return GetLevelFolded(FoldPathCase(user_name).View(), path.Folded());
}

EPermissionLevel PermissionsTable::GetLevelFolded(StringView folded_user, StringView folded_depot_path) const
{
	for (size_t index = mRows.Size(); index > 0; --index)
	{
		const PermissionRow& row = mRows[index - 1];

		if (SubjectMatchesFolded(row, folded_user) && row.Pattern.MatchesFolded(folded_depot_path))
		{
			return row.Level;
		}
	}

	return EPermissionLevel::None;
}

bool PermissionsTable::IsAdministrator(StringView user_name) const
{
	return IsAdministratorFolded(FoldPathCase(user_name).View());
}

bool PermissionsTable::IsAdministratorFolded(StringView folded_user) const
{
	for (size_t index = mRows.Size(); index > 0; --index)
	{
		const PermissionRow& row = mRows[index - 1];

		if (SubjectMatchesFolded(row, folded_user) && row.Pattern.View() == kAllDepotPaths)
		{
			return row.Level >= EPermissionLevel::Admin;
		}
	}

	return false;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

#include <format>

namespace CR {

class DepotPath;

CR_DECLARE_ENUM_TYPED(EPermissionLevel, uint8, None = 0, Read = 1, Write = 2, Admin = 3);

Result<EPermissionLevel> ParsePermissionLevel(StringView text);

StringView FormatPermissionLevel(EPermissionLevel level);

struct PermissionRow
{
	String Subject;
	String FoldedSubject;

	bool bIsGroup = false;

	EPermissionLevel Level = EPermissionLevel::None;
	PathPattern Pattern;
};

class PermissionsTable
{
public:
	PermissionsTable() = default;

	Result<> AddRow(StringView subject, bool is_group, StringView level, StringView pattern);
	Result<> AddRow(StringView subject, bool is_group, EPermissionLevel level, StringView pattern);
	Result<> AddRow(StringView subject, bool is_group, EPermissionLevel level, PathPattern pattern);

	EPermissionLevel GetLevel(StringView user_name, StringView depot_path) const;
	EPermissionLevel GetLevel(StringView user_name, const DepotPath& path) const;

	EPermissionLevel GetLevelFolded(StringView folded_user, StringView folded_depot_path) const;

	bool IsAdministrator(StringView user_name) const;
	bool IsAdministratorFolded(StringView folded_user) const;

	CR_FORCEINLINE const Array<PermissionRow>& Rows() const
	{
		return mRows;
	}

private:
	Array<PermissionRow> mRows;
};

} // namespace CR

template <>
struct std::formatter<CR::EPermissionLevel, char> : std::formatter<CR::StringView, char>
{
	template <typename FormatContext>
	auto format(CR::EPermissionLevel level, FormatContext& context) const
	{
		return std::formatter<CR::StringView, char>::format(CR::FormatPermissionLevel(level), context);
	}
};

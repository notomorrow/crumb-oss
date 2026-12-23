// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

namespace CR {

struct MergeSettings
{
	StringView YoursLabel;
	StringView BaseLabel;
	StringView TheirsLabel;
	ELineEndings LineEndings = ELineEndings::LF;
	DiffSettings Diff;
};

struct MergeConflict
{
	size_t BaseStart = 0;
	size_t BaseCount = 0;

	size_t YoursStart = 0;
	size_t YoursCount = 0;

	size_t TheirsStart = 0;
	size_t TheirsCount = 0;

	size_t MergedStart = 0;
	size_t MergedCount = 0;

	bool operator==(const MergeConflict& other) const = default;
};

struct MergeResult
{
	String Text;
	Array<MergeConflict> Conflicts;

	size_t GetConflictCount() const
	{
		return Conflicts.Size();
	}

	bool HasConflicts() const
	{
		return !Conflicts.IsEmpty();
	}
};

MergeResult MergeText(StringView base, StringView yours, StringView theirs, const MergeSettings& settings = {});

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/VerifyWorkspace.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

namespace CR {

ClientResult<VerifyWorkspaceResult> VerifyWorkspace(
	Workspace& workspace,
	Span<const String> paths,
	StringView current_folder)
{
	Array<PathPattern> filters;

	if (!paths.IsEmpty())
	{
		CR_TRY_ASSIGN(const Array<String> texts, ResolvePathPatterns(workspace, paths, current_folder));

		for (const String& text : texts)
		{
			CR_TRY_ASSIGN(PathPattern parsed, PathPattern::Parse(text.View()));
			filters.PushBack(std::move(parsed));
		}
	}

	auto matches = [&](StringView path) {
		if (filters.IsEmpty())
		{
			return true;
		}

		for (const PathPattern& pattern : filters)
		{
			if (pattern.Matches(path))
			{
				return true;
			}
		}

		return false;
	};

	VerifyWorkspaceResult result;
	Result<> walked = workspace.GetHaveList().ForEach([&](const HaveRow& row) -> Result<> {
		if (!matches(row.Path.View()))
		{
			return {};
		}

		++result.Checked;
		CR_TRY_ASSIGN(const Optional<OpenedRow> opened, workspace.GetHaveList().FindOpened(row.Path.View()));

		if (opened.HasValue())
		{
			return {};
		}

		CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(row.Path.View()));

		if (!FileExists(local.View()))
		{
			result.Issues.PushBack(VerifyIssue{row.Path, String("missing"), Format("expected @{} on disk", row.Change)});

			return {};
		}

		Result<StoredFormHash> hashed = HashStoredForm(local.View(), row.Type);

		if (!hashed)
		{
			result.Issues.PushBack(VerifyIssue{row.Path, String("unreadable"), String(hashed.error().Message())});

			return {};
		}

		if (hashed->Id != row.ContentId)
		{
			result.Issues.PushBack(VerifyIssue{row.Path, String("mismatch"), Format("differs from have @{}", row.Change)});
		}

		return {};
	});

	if (!walked)
	{
		return RemoteError(std::move(walked.error()));
	}

	return result;
}

} // namespace CR

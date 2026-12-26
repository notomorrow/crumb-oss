// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/VerifyWorkspace.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

namespace CR {

ClientResult<VerifyWorkspaceResult> VerifyWorkspace(
	Workspace& workspace,
	Span<const String> paths,
	StringView current_folder,
	TaskSystem* tasks)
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

	CR_TRY_ASSIGN(const Array<OpenedRow> opened_rows, workspace.GetHaveList().GetOpened());
	HashSet<String> opened_folded;
	opened_folded.Reserve(opened_rows.Size());

	for (const OpenedRow& row : opened_rows)
	{
		opened_folded.Insert(row.FoldedPath);
	}

	struct VerifyTarget
	{
		String StreamPath;
		String LocalPath;
		ChangeId Change{};
		ContentHash ContentId;
		FileType Type;
	};

	VerifyWorkspaceResult result;
	Array<VerifyTarget> targets;
	Result<> walked = workspace.GetHaveList().ForEach([&](const HaveRow& row) -> Result<> {
		if (!matches(row.Path.View()))
		{
			return {};
		}

		++result.Checked;

		if (opened_folded.Contains(row.FoldedPath.View()))
		{
			return {};
		}

		CR_TRY_ASSIGN(String local, workspace.ToLocalPath(row.Path.View()));
		targets.PushBack(VerifyTarget{row.Path, std::move(local), row.Change, row.ContentId, row.Type});

		return {};
	});

	if (!walked)
	{
		return RemoteError(std::move(walked.error()));
	}

	if (targets.IsEmpty())
	{
		return result;
	}

	Array<Optional<VerifyIssue>> issues;
	issues.Resize(targets.Size());

	auto verify_one = [&](uint32 index) {
		const VerifyTarget& target = targets[index];

		if (!FileExists(target.LocalPath.View()))
		{
			issues[index] = VerifyIssue{target.StreamPath, String("missing"), Format("expected @{} on disk", target.Change)};

			return;
		}

		Result<StoredFormHash> hashed = HashStoredForm(target.LocalPath.View(), target.Type);

		if (!hashed)
		{
			issues[index] = VerifyIssue{target.StreamPath, String("unreadable"), String(hashed.error().Message())};

			return;
		}

		if (hashed->Id != target.ContentId)
		{
			issues[index] = VerifyIssue{target.StreamPath, String("mismatch"), Format("differs from have @{}", target.Change)};
		}
	};

	if (tasks != nullptr && tasks->IsRunning() && targets.Size() >= 2)
	{
		tasks->ParallelForEach(static_cast<uint32>(targets.Size()), verify_one);
	}
	else
	{
		for (uint32 index = 0; index < targets.Size(); ++index)
		{
			verify_one(index);
		}
	}

	for (Optional<VerifyIssue>& issue : issues)
	{
		if (issue.HasValue())
		{
			result.Issues.PushBack(std::move(*issue));
		}
	}

	return result;
}

} // namespace CR

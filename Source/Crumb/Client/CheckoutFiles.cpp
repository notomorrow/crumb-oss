// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/CheckoutFiles.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

namespace CR {

namespace {

Array<OpenFileEntry> MakeEditEntries(Span<const MatchedFile> files, PendingChangeId change, Array<SkippedFile>& out_skipped)
{
	Array<OpenFileEntry> entries;

	for (const MatchedFile& file : files)
	{
		if (file.Opened.HasValue())
		{
			if (IsRemovingAction(file.Opened->Action))
			{
				out_skipped.PushBack(SkippedFile{file.StreamPath, Format("opened for {}; revert it first", file.Opened->Action)});
				continue;
			}

			if (file.Opened->PendingChange != change)
			{
				out_skipped.PushBack(SkippedFile{file.StreamPath, Format("opened in {}; move it with change move", file.Opened->PendingChange)});
				continue;
			}
		}

		OpenFileEntry& entry = entries.EmplaceBack();
		entry.StreamPath = file.StreamPath;
		entry.BaseChange = file.Have.HasValue() ? file.Have->Change : ChangeId(0);

		if (file.Opened.HasValue())
		{
			entry.Type = file.Opened->Type;
		}
		else if (file.Have.HasValue())
		{
			entry.Type = file.Have->Type;
		}
	}

	return entries;
}

ClientResult<> OpenForEdit(Workspace& workspace, Connection& connection, PendingChangeId change, Span<const OpenFileEntry> entries, OpeningResult& out_result)
{
	return OpenFilesInBatches(
		workspace,
		connection,
		change,
		EFileAction::Edit,
		entries,
		[&](const OpenedRecord& record, HaveListBatch&) -> Result<> {
			CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(record.StreamPath.View()));

			if (FileExists(local.View()))
			{
				CR_TRY(MakeWritable(workspace, record.StreamPath.View()));
			}

			return {};
		},
		out_result);
}

} // namespace

ClientResult<CheckoutResult> CheckoutFiles(Workspace& workspace, Connection& connection, const CheckoutOptions& options)
{
	if (options.Paths.IsEmpty())
	{
		return RemoteError(Error(String("Name the files to check out")));
	}

	CheckoutResult result;
	CR_TRY_ASSIGN(const Array<MatchedFile> files, MatchWorkspaceFiles(workspace, options.Paths, options.CurrentFolder, true, result.Skipped));
	const Array<OpenFileEntry> entries = MakeEditEntries(Span<const MatchedFile>(files.Data(), files.Size()), options.Change, result.Skipped);
	OpeningResult opening;
	CR_TRY(OpenForEdit(workspace, connection, options.Change, Span<const OpenFileEntry>(entries.Data(), entries.Size()), opening));

	Array<OpenedRecord> refused;
	Array<String> stale;

	for (OpenedRecord& record : opening.Refused)
	{
		if (options.bSyncFirst && record.Refusal == EErrorCode::OutOfDate)
		{
			stale.PushBack(record.StreamPath);
		}
		else
		{
			refused.PushBack(std::move(record));
		}
	}

	if (!stale.IsEmpty())
	{
		SyncOptions sync;
		sync.Paths = Span<const String>(stale.Data(), stale.Size());
		sync.Transfer = options.Transfer;
		CR_TRY(SyncFiles(workspace, connection, options.pCache, sync));
		result.Synced = stale;

		Array<SkippedFile> ignored;
		CR_TRY_ASSIGN(const Array<MatchedFile> synced, MatchWorkspaceFiles(workspace, Span<const String>(stale.Data(), stale.Size()), StringView(), true, ignored));
		const Array<OpenFileEntry> retry = MakeEditEntries(Span<const MatchedFile>(synced.Data(), synced.Size()), options.Change, result.Skipped);
		OpeningResult second;
		CR_TRY(OpenForEdit(workspace, connection, options.Change, Span<const OpenFileEntry>(retry.Data(), retry.Size()), second));

		for (OpenedRecord& record : second.Opened)
		{
			opening.Opened.PushBack(std::move(record));
		}

		for (OpenedRecord& record : second.Refused)
		{
			refused.PushBack(std::move(record));
		}
	}

	result.Opened = std::move(opening.Opened);
	result.Refused = std::move(refused);

	return result;
}

} // namespace CR

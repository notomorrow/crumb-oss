// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/DeleteFiles.hpp>

#include <Core/Format.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>

namespace CR {

ClientResult<OpeningResult> DeleteFiles(Workspace& workspace, Connection& connection, const DeleteOptions& options)
{
	if (options.Paths.IsEmpty())
	{
		return RemoteError(Error(String("Name the files to delete")));
	}

	OpeningResult result;
	CR_TRY_ASSIGN(const Array<MatchedFile> files, MatchWorkspaceFiles(workspace, options.Paths, options.CurrentFolder, false, result.Skipped));
	Array<OpenFileEntry> entries;

	for (const MatchedFile& file : files)
	{
		if (file.Opened.HasValue())
		{
			const bool same = file.Opened->Action == EFileAction::Delete && file.Opened->PendingChange == options.Change;

			if (!same)
			{
				result.Skipped.PushBack(SkippedFile{file.StreamPath, Format("already opened for {}; revert it first", file.Opened->Action)});
				continue;
			}
		}

		OpenFileEntry& entry = entries.EmplaceBack();
		entry.StreamPath = file.StreamPath;
		entry.BaseChange = file.Have->Change;
		entry.Type = file.Have->Type;
	}

	CR_TRY(OpenFilesInBatches(
		workspace,
		connection,
		options.Change,
		EFileAction::Delete,
		Span<const OpenFileEntry>(entries.Data(), entries.Size()),
		[&](const OpenedRecord& record, HaveListBatch&) -> Result<> {
			CR_TRY(RemoveWorkspaceFile(workspace, record.StreamPath.View()));

			return {};
		},
		result));

	return result;
}

} // namespace CR

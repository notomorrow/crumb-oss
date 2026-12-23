// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/GetStatus.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/ListOpened.hpp>
#include <Crumb/Client/Workspace/FindMovedFiles.hpp>
#include <Crumb/Client/Workspace/IgnoreRules.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

namespace CR {

ClientResult<WorkspaceScan> GetStatus(Workspace& workspace, Connection* connection, const StatusOptions& options)
{
	if (connection != nullptr)
	{
		CR_TRY(RefreshOpenedCopy(workspace, *connection));
	}

	CR_TRY_ASSIGN(const IgnoreRules rules, IgnoreRules::Load(workspace.GetIgnorePath().View()));
	WorkspaceScanOptions scan_options;
	scan_options.bVerify = options.bVerify;
	scan_options.bIncludeUnchanged = options.bIncludeUnchanged;
	scan_options.pTasks = options.pTasks;

	if (options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(WorkspaceScan scan, ScanWorkspace(workspace, rules, scan_options));

		if (options.bFindMoves)
		{
			FindMovedFiles(workspace, scan, options.pTasks);
		}

		return scan;
	}

	WorkspaceScan merged;
	HashSet<String> seen_paths;
	HashSet<String> seen_folders;

	for (const String& path : options.Paths)
	{
		CR_TRY_ASSIGN(const String stream_path, workspace.ResolveStreamPath(path.View(), options.CurrentFolder));
		const String local = stream_path.IsEmpty() ? String(workspace.GetRoot()) : JoinPath(workspace.GetRoot(), stream_path.View());
		const bool folder = stream_path.IsEmpty() || FolderExists(local.View());
		const String scan_folder = folder ? stream_path : String(FolderOf(stream_path.View()));
		scan_options.Folder = scan_folder.View();
		CR_TRY_ASSIGN(WorkspaceScan scan, ScanWorkspace(workspace, rules, scan_options));
		const String folded = FoldPathCase(stream_path.View());

		for (WorkspaceFileStatus& file : scan.Files)
		{
			const String file_folded = FoldPathCase(file.StreamPath.View());

			if ((folder || file_folded == folded) && seen_paths.Insert(file_folded))
			{
				merged.Files.PushBack(std::move(file));
			}
		}

		if (seen_folders.Insert(FoldPathCase(scan_folder.View())))
		{
			merged.NumOnDisk += scan.NumOnDisk;
			merged.NumHashed += scan.NumHashed;
			merged.NumRefreshed += scan.NumRefreshed;
		}
	}

	if (options.bFindMoves)
	{
		FindMovedFiles(workspace, merged, options.pTasks);
	}

	return merged;
}

} // namespace CR

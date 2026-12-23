// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>

namespace CR {

class IgnoreRules;
class TaskSystem;
class Workspace;

enum class EWorkspaceFileState : uint8
{
	Unchanged,
	Opened,
	Hijacked,
	Missing,
	Untracked,
};

struct WorkspaceFileStatus
{
	String StreamPath;
	String LocalPath;

	EWorkspaceFileState State = EWorkspaceFileState::Unchanged;

	bool bOnDisk = false;
	bool bDiffersFromBase = false;
	bool bNeedsResolve = false;
	bool bHashed = false;
	bool bUnreadable = false;
	bool bBadName = false;

	uint64 Size = 0;
	int64 WriteTime = 0;

	ContentHash HashedId;

	Optional<HaveRow> Have;
	Optional<OpenedRow> Opened;

	String MoveSource;
	String MoveTarget;
};

struct WorkspaceScanOptions
{
	StringView Folder;

	bool bVerify = false;
	bool bIncludeUnchanged = false;
	bool bRefreshWriteTimes = false;

	TaskSystem* pTasks = nullptr;
};

struct WorkspaceScan
{
	Array<WorkspaceFileStatus> Files;

	uint64 NumOnDisk = 0;
	uint64 NumHashed = 0;
	uint64 NumRefreshed = 0;
};

Result<WorkspaceScan> ScanWorkspace(
	Workspace& workspace,
	const IgnoreRules& ignore_rules,
	const WorkspaceScanOptions& options = {});

} // namespace CR

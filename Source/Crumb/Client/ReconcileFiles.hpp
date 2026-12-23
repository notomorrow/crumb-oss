// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Workspace/ScanWorkspace.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class TaskSystem;
class Workspace;










struct ReconcileEntry
{
	String StreamPath;
	EFileAction Action = EFileAction::Edit;
	ChangeId BaseChange = {};
	FileType Type;
	String LocalPath;
	String MoveSource;
	String MoveTarget;
};







struct ReconcileOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	bool bPreview = false;
	PendingChangeId Change = kDefaultPendingChange;
	TaskSystem* pTasks = nullptr;
};








struct ReconcileResult
{
	Array<ReconcileEntry> Planned;
	Array<OpenedRecord> Opened;
	Array<OpenedRecord> Refused;
	Array<SkippedFile> Skipped;
	bool bPreview = false;
};





Array<ReconcileEntry> PlanReconcile(const WorkspaceScan& scan, Array<SkippedFile>& out_skipped);





ClientResult<ReconcileResult> ReconcileFiles(Workspace& workspace, Connection& connection, const ReconcileOptions& options);

} // namespace CR

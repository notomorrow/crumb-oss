// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class TaskSystem;
class Workspace;

struct AddFilesOptions
{
	Span<const String> Paths;
	StringView CurrentFolder;
	Optional<FileType> Type;
	PendingChangeId Change = kDefaultPendingChange;
	TaskSystem* pTasks = nullptr;
};

struct AddedFile
{
	String StreamPath;
	FileType Type;
};

struct SkippedFile
{
	String Path;
	String Reason;
};

struct AddFilesResult
{
	Array<AddedFile> Added;
	Array<SkippedFile> Skipped;
};

ClientResult<AddFilesResult> PlanAddFiles(Workspace& workspace, const AddFilesOptions& options);
ClientResult<AddFilesResult> AddFiles(Workspace& workspace, Connection& connection, const AddFilesOptions& options);

} // namespace CR

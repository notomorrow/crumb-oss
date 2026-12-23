// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class Connection;
class Workspace;

struct OpeningResult
{
	Array<OpenedRecord> Opened;
	Array<OpenedRecord> Refused;
	Array<SkippedFile> Skipped;
};

struct MatchedFile
{
	String StreamPath;
	Optional<HaveRow> Have;
	Optional<OpenedRow> Opened;
};

ClientResult<Array<MatchedFile>> MatchWorkspaceFiles(
	Workspace& workspace,
	Span<const String> paths,
	StringView current_folder,
	bool include_opened_only,
	Array<SkippedFile>& out_skipped);

using OpenedFileVisitor = FunctionRef<Result<>(const OpenedRecord& record, HaveListBatch& batch)>;

ClientResult<> OpenFilesInBatches(
	Workspace& workspace,
	Connection& connection,
	PendingChangeId change,
	EFileAction action,
	Span<const OpenFileEntry> entries,
	OpenedFileVisitor visit,
	OpeningResult& out_result);

Result<> RecordOpenedFiles(Workspace& workspace, Span<const OpenedRecord> records);

} // namespace CR

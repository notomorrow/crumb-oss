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
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>

namespace CR {

class Connection;
class Workspace;

struct MoveOptions
{
	StringView Source;
	StringView Target;
	StringView CurrentFolder;
	PendingChangeId Change = kDefaultPendingChange;
	Optional<FileType> Type;
	bool bKeepLocal = false;
};

struct MovePlan
{
	Array<MoveFileEntry> Moves;
	Array<SkippedFile> Skipped;
};

struct MoveResult
{
	Array<MovedFileRecord> Moved;
	Array<OpenedRecord> Refused;
	Array<SkippedFile> Skipped;
};

ClientResult<MovePlan> PlanMoveFiles(Workspace& workspace, const MoveOptions& options);

ClientResult<> OpenMoves(
	Workspace& workspace,
	Connection& connection,
	PendingChangeId change,
	Span<const MoveFileEntry> moves,
	bool keep_local,
	MoveResult& out_result);

ClientResult<MoveResult> MoveFiles(Workspace& workspace, Connection& connection, const MoveOptions& options);

} // namespace CR

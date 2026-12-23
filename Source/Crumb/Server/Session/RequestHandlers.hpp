// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>
#include <Crumb/Server/Session/ServerSession.hpp>

namespace CR {

struct DepotChange;
struct DepotOpenedFile;
struct DepotPendingChange;
struct DepotRevision;
struct DepotShelf;
struct DepotShelvedFile;
struct DepotWorkspace;
struct ChangeRecord;
struct FileRecord;
struct OpenedRecord;
struct PendingChangeRecord;
struct ShelfRecord;
struct ShelvedFileRecord;
struct WorkspaceRecord;
class PathPattern;

using RequestHandler = DepotResult<> (*)(ServerSession& session, const Frame& request);

// Session (SessionHandlers.cpp).
DepotResult<> HandleHello(ServerSession& session, const Frame& request);
DepotResult<> HandleLogin(ServerSession& session, const Frame& request);
DepotResult<> HandleLogout(ServerSession& session, const Frame& request);
DepotResult<> HandleUseWorkspace(ServerSession& session, const Frame& request);

// Workspaces (WorkspaceHandlers.cpp).
DepotResult<> HandleCreateWorkspace(ServerSession& session, const Frame& request);
DepotResult<> HandleUpdateWorkspace(ServerSession& session, const Frame& request);
DepotResult<> HandleDeleteWorkspace(ServerSession& session, const Frame& request);
DepotResult<> HandleListWorkspaces(ServerSession& session, const Frame& request);

// Reading history (HistoryHandlers.cpp).
DepotResult<> HandleListFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleListChangedFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleListChanges(ServerSession& session, const Frame& request);
DepotResult<> HandleDescribeChange(ServerSession& session, const Frame& request);
DepotResult<> HandleFileLog(ServerSession& session, const Frame& request);
DepotResult<> HandleResolveRevisions(ServerSession& session, const Frame& request);
DepotResult<> HandleUpdateChange(ServerSession& session, const Frame& request);

// Streams (StreamHandlers.cpp).
DepotResult<> HandleCreateStream(ServerSession& session, const Frame& request);
DepotResult<> HandleListStreams(ServerSession& session, const Frame& request);
DepotResult<> HandleCloseStream(ServerSession& session, const Frame& request);

// Pancakes (PancakeHandlers.cpp).
DepotResult<> HandleCreateStack(ServerSession& session, const Frame& request);
DepotResult<> HandleListStacks(ServerSession& session, const Frame& request);
DepotResult<> HandlePublishPancake(ServerSession& session, const Frame& request);
DepotResult<> HandleListPancakes(ServerSession& session, const Frame& request);
DepotResult<> HandleGetPancake(ServerSession& session, const Frame& request);
DepotResult<> HandleWithdrawPancake(ServerSession& session, const Frame& request);

// Opening (OpeningHandlers.cpp), workspace.
DepotResult<> HandleOpenFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleMoveFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleRevertFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleReopenFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleLockFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleUnlockFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleListOpened(ServerSession& session, const Frame& request);

// Pending changes (PendingChangeHandlers.cpp), workspace.
DepotResult<> HandleCreatePendingChange(ServerSession& session, const Frame& request);
DepotResult<> HandleUpdatePendingChange(ServerSession& session, const Frame& request);
DepotResult<> HandleDeletePendingChange(ServerSession& session, const Frame& request);
DepotResult<> HandleListPendingChanges(ServerSession& session, const Frame& request);

// Resolve (ResolveHandlers.cpp), workspace.
DepotResult<> HandleScheduleResolve(ServerSession& session, const Frame& request);
DepotResult<> HandleRecordResolve(ServerSession& session, const Frame& request);

// Content (ContentHandlers.cpp).
DepotResult<> HandleGetChunkLists(ServerSession& session, const Frame& request);
DepotResult<> HandleHasChunks(ServerSession& session, const Frame& request);
DepotResult<> HandlePutChunks(ServerSession& session, const Frame& request);
DepotResult<> HandleGetChunks(ServerSession& session, const Frame& request);

// Submit (SubmitHandlers.cpp), workspace except SubmitShelf which needs login.
DepotResult<> HandleBeginSubmit(ServerSession& session, const Frame& request);
DepotResult<> HandleCommitSubmit(ServerSession& session, const Frame& request);
DepotResult<> HandleSubmitShelf(ServerSession& session, const Frame& request);

// Shelves (ShelfHandlers.cpp).
DepotResult<> HandleShelveFiles(ServerSession& session, const Frame& request);
DepotResult<> HandleListShelves(ServerSession& session, const Frame& request);
DepotResult<> HandleDescribeShelf(ServerSession& session, const Frame& request);
DepotResult<> HandleDeleteShelf(ServerSession& session, const Frame& request);
DepotResult<> HandleUnshelveFiles(ServerSession& session, const Frame& request);

// Admin (AdminHandlers.cpp).
DepotResult<> HandleCreateDepot(ServerSession& session, const Frame& request);
DepotResult<> HandleCreateUser(ServerSession& session, const Frame& request);
DepotResult<> HandleGetServerInfo(ServerSession& session, const Frame& request);

template <IsMessage T>
DepotResult<> SendResponseFrame(ServerSession& session, const Frame& request, const T& message, bool more)
{
	CR_TRY(SendMessage(
		session.GetStream(),
		request.Header.RequestId,
		message,
		more ? EFrameFlags::More : EFrameFlags::None));

	return {};
}

template <IsMessage T>
DepotResult<> SendResponse(ServerSession& session, const Frame& request, const T& message)
{
	return SendResponseFrame(session, request, message, false);
}

FileRecord MakeFileRecord(const DepotRevision& revision);

ChangeRecord MakeChangeRecord(const DepotChange& change, uint32 description_limit);

WorkspaceRecord MakeWorkspaceRecord(const DepotWorkspace& workspace);

OpenedRecord MakeWireOpenedRecord(
	const DepotOpenedFile& file,
	WorkspaceId workspace,
	StringView workspace_name,
	StringView user_name);

OpenedRecord MakeWireOpenedRecord(const DepotOpenedFile& file, const ServerSession& session);

PendingChangeRecord MakeWirePendingChangeRecord(const DepotPendingChange& change);

ShelfRecord MakeWireShelfRecord(const DepotShelf& shelf, uint32 description_limit);

ShelvedFileRecord MakeWireShelvedFileRecord(const DepotShelvedFile& file);

DepotResult<> ParseRequestPatterns(Span<const String> texts, Array<PathPattern>& out_patterns);

DepotResult<const SessionWorkspace*> RequireWorkspace(const ServerSession& session);

} // namespace CR

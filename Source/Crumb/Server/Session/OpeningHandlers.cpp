// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>

namespace CR {

namespace {

template <typename T>
DepotResult<> SendOpenedRecords(
	ServerSession& session,
	const Frame& request,
	Array<OpenedRecord>& records,
	Array<OpenedRecord> T::* field)
{
	T response;

	for (OpenedRecord& record : records)
	{
		if ((response.*field).Size() == kMaxOpenedRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			(response.*field).Clear();
		}

		(response.*field).PushBack(std::move(record));
	}

	return SendResponse(session, request, response);
}

Array<OpenedRecord> MakeOwnRecords(const ServerSession& session, Span<const DepotOpenedFile> files)
{
	Array<OpenedRecord> records;
	records.Reserve(files.Size());

	for (const DepotOpenedFile& file : files)
	{
		records.PushBack(MakeWireOpenedRecord(file, session));
	}

	return records;
}

bool MatchesAny(Span<const PathPattern> patterns, StringView path)
{
	if (patterns.IsEmpty())
	{
		return true;
	}

	for (const PathPattern& pattern : patterns)
	{
		if (pattern.Matches(path))
		{
			return true;
		}
	}

	return false;
}

DepotResult<> ParseWritePatterns(const ServerSession& session, Span<const String> texts, Array<PathPattern>& out_patterns)
{
	if (texts.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The request names at least one path or pattern");
	}

	CR_TRY(ParseRequestPatterns(texts, out_patterns));
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const StringView stream_root = session.GetWorkspace()->StreamRoot.View();
	const String folded_root = FoldPathCase(stream_root);

	for (const String& text : texts)
	{
		CR_TRY(permissions.CheckWithFoldedRoot(stream_root, folded_root.View(), text.View(), EPathAccess::Write));
	}

	return {};
}

} // namespace

DepotResult<> HandleOpenFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const OpenFilesRequest open, DecodeRequest<OpenFilesRequest>(session, request));

	if (open.Action != EFileAction::Add && open.Action != EFileAction::Edit && open.Action != EFileAction::Delete)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "OpenFiles opens for Add, Edit or Delete, not {}. Moves use MoveFiles", open.Action);
	}

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const String folded_root = FoldPathCase(workspace->StreamRoot.View());

	Array<DepotOpenFile> files;
	files.Reserve(open.Files.Size());

	for (const OpenFileEntry& entry : open.Files)
	{
		CR_TRY(permissions.CheckWithFoldedRoot(
			workspace->StreamRoot.View(),
			folded_root.View(),
			entry.StreamPath.View(),
			EPathAccess::Write));
		DepotOpenFile& file = files.EmplaceBack();
		file.Path = entry.StreamPath;
		file.HaveChange = entry.BaseChange;
		file.Type = entry.Type;
		file.bTypeFromUser = entry.bTypeFromUser;
	}

	CR_TRY_ASSIGN(
		const Array<DepotOpenedFile> opened,
		session.GetDepot().OpenFiles(workspace->Id, session.GetUser(), open.Change, open.Action, files));

	if (opened.Size() != open.Files.Size())
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "{} files were asked to open and {} came back", open.Files.Size(), opened.Size());
	}

	OpenFilesResponse response;
	response.Files = MakeOwnRecords(session, opened);

	return SendResponse(session, request, response);
}

DepotResult<> HandleMoveFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const MoveFilesRequest move, DecodeRequest<MoveFilesRequest>(session, request));

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const String folded_root = FoldPathCase(workspace->StreamRoot.View());

	Array<DepotMoveFile> moves;
	moves.Reserve(move.Files.Size());

	for (const MoveFileEntry& entry : move.Files)
	{
		CR_TRY(permissions.CheckWithFoldedRoot(
			workspace->StreamRoot.View(),
			folded_root.View(),
			entry.SourcePath.View(),
			EPathAccess::Write));
		CR_TRY(permissions.CheckWithFoldedRoot(
			workspace->StreamRoot.View(),
			folded_root.View(),
			entry.TargetPath.View(),
			EPathAccess::Write));
		DepotMoveFile& depot_move = moves.EmplaceBack();
		depot_move.Source = entry.SourcePath;
		depot_move.Target = entry.TargetPath;
		depot_move.HaveChange = entry.SourceBaseChange;
		depot_move.Type = entry.Type;
		depot_move.bTypeFromUser = entry.bTypeFromUser;
	}

	CR_TRY_ASSIGN(
		const Array<DepotMovedFile> moved,
		session.GetDepot().MoveFiles(workspace->Id, session.GetUser(), move.Change, moves));

	if (moved.Size() != move.Files.Size())
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "{} moves were asked for and {} came back", move.Files.Size(), moved.Size());
	}

	MoveFilesResponse response;
	response.Files.Reserve(moved.Size());

	for (const DepotMovedFile& file : moved)
	{
		MovedFileRecord& record = response.Files.EmplaceBack();
		record.Target = MakeWireOpenedRecord(file.Target, session);
		record.bSourceOpened = file.bSourceOpened;

		if (file.bSourceOpened)
		{
			record.Source = MakeWireOpenedRecord(file.Source, session);
		}
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleRevertFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const RevertFilesRequest revert, DecodeRequest<RevertFilesRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseWritePatterns(session, revert.Patterns, patterns));

	Optional<PendingChangeId> only_change;

	if (revert.bOnlyChange)
	{
		only_change = revert.Change;
	}

	CR_TRY_ASSIGN(
		const Array<DepotRevertedFile> reverted,
		session.GetDepot().RevertOpened(workspace->Id, session.GetUser(), patterns, only_change));

	Array<OpenedRecord> records;
	records.Reserve(reverted.Size());

	for (const DepotRevertedFile& file : reverted)
	{
		records.PushBack(MakeWireOpenedRecord(file.File, session));
	}

	return SendOpenedRecords(session, request, records, &RevertFilesResponse::Reverted);
}

DepotResult<> HandleReopenFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const ReopenFilesRequest reopen, DecodeRequest<ReopenFilesRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseWritePatterns(session, reopen.Patterns, patterns));

	Optional<PendingChangeId> change;
	Optional<FileType> type;

	if (reopen.bSetChange)
	{
		change = reopen.Change;
	}

	if (reopen.bSetType)
	{
		type = reopen.Type;
	}

	CR_TRY_ASSIGN(
		const Array<DepotOpenedFile> reopened,
		session.GetDepot().ReopenFiles(workspace->Id, session.GetUser(), patterns, change, type));
	Array<OpenedRecord> records = MakeOwnRecords(session, reopened);

	return SendOpenedRecords(session, request, records, &ReopenFilesResponse::Files);
}

DepotResult<> HandleLockFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const LockFilesRequest lock, DecodeRequest<LockFilesRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseWritePatterns(session, lock.Patterns, patterns));

	CR_TRY_ASSIGN(const Array<DepotOpenedFile> locked, session.GetDepot().LockFiles(workspace->Id, session.GetUser(), patterns));
	Array<OpenedRecord> records = MakeOwnRecords(session, locked);

	return SendOpenedRecords(session, request, records, &LockFilesResponse::Files);
}

DepotResult<> HandleUnlockFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const UnlockFilesRequest unlock, DecodeRequest<UnlockFilesRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseWritePatterns(session, unlock.Patterns, patterns));

	CR_TRY_ASSIGN(
		const DepotUnlockResult result,
		session.GetDepot().UnlockFiles(workspace->Id, session.GetUser(), patterns, unlock.bForce));

	UnlockFilesResponse response;

	const auto make_room = [&]() -> DepotResult<> {
		if (response.Unlocked.Size() + response.Broken.Size() < kMaxOpenedRecordsPerFrame)
		{
			return {};
		}

		CR_TRY(SendResponseFrame(session, request, response, true));
		response.Unlocked.Clear();
		response.Broken.Clear();

		return {};
	};

	for (const DepotOpenedFile& file : result.Unlocked)
	{
		CR_TRY(make_room());
		response.Unlocked.PushBack(MakeWireOpenedRecord(file, session));
	}

	for (const DepotBrokenOpen& broken : result.Broken)
	{
		CR_TRY(make_room());
		OpenedRecord& record = response.Broken.EmplaceBack();
		record = MakeWireOpenedRecord(
			broken.File,
			broken.Holder.Workspace,
			broken.Holder.WorkspaceName.View(),
			broken.Holder.UserName.View());
		record.bLocked = false;
		record.LockWorkspaceName = broken.Holder.WorkspaceName;
		record.LockUserName = broken.Holder.UserName;
		record.LockTime = broken.Holder.Since;
		record.Refusal = EErrorCode::None;
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleListOpened(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const ListOpenedRequest list, DecodeRequest<ListOpenedRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseRequestPatterns(list.Patterns, patterns));

	Depot& depot = session.GetDepot();
	ListOpenedResponse response;

	const auto add_record = [&](OpenedRecord&& record) -> Result<> {
		if (response.Files.Size() == kMaxOpenedRecordsPerFrame)
		{
			DepotResult<> sent = SendResponseFrame(session, request, response, true);

			if (!sent.has_value())
			{
				return Error(std::move(sent.error()));
			}

			response.Files.Clear();
		}

		response.Files.PushBack(std::move(record));

		return {};
	};

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const bool unrestricted_read = permissions.HasUnrestrictedRead(workspace->StreamRoot.View());
	const String folded_root = unrestricted_read ? String() : FoldPathCase(workspace->StreamRoot.View());

	if (list.bAllWorkspaces)
	{
		CR_TRY(depot.ForEachStreamOpened(workspace->Stream, [&](const DepotStreamOpenedFile& entry) -> Result<> {
			if (list.bOnlyChange && entry.File.Change != list.Change)
			{
				return {};
			}

			if (!MatchesAny(patterns, entry.File.Path.View()) ||
			    (!unrestricted_read && !permissions.MayListWithFoldedRoot(folded_root.View(), entry.File.Path.View())))
			{
				return {};
			}

			return add_record(MakeWireOpenedRecord(entry.File, entry.Workspace, entry.WorkspaceName.View(), entry.OwnerName.View()));
		}));
	}
	else
	{
		CR_TRY_ASSIGN(const DepotWorkspace own, depot.GetWorkspace(workspace->Id));

		CR_TRY(depot.ForEachOpened(own.Id, [&](const DepotOpenedFile& file) -> Result<> {
			if (list.bOnlyChange && file.Change != list.Change)
			{
				return {};
			}

			if (!MatchesAny(patterns, file.Path.View()) ||
			    (!unrestricted_read && !permissions.MayListWithFoldedRoot(folded_root.View(), file.Path.View())))
			{
				return {};
			}

			return add_record(MakeWireOpenedRecord(file, own.Id, own.Settings.Name.View(), own.OwnerName.View()));
		}));
	}

	return SendResponse(session, request, response);
}

} // namespace CR

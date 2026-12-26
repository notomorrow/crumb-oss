// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/Utf8.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/ShelfMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>
#include <Crumb/Server/Session/StoredContentCheck.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

#include <utility>

namespace CR {

namespace {

bool MatchesAnyPattern(Span<const PathPattern> patterns, StringView folded_path)
{
	if (patterns.IsEmpty())
	{
		return true;
	}

	for (const PathPattern& pattern : patterns)
	{
		if (pattern.MatchesFolded(folded_path))
		{
			return true;
		}
	}

	return false;
}

} // namespace

DepotResult<> HandleShelveFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	Result<ShelvePlan> received = ReceiveShelveFiles(session.GetStream(), request);

	if (!received.has_value())
	{
		session.CloseAfterReply();

		return DepotError(EErrorCode::InvalidArgument, String(received.error().Message()));
	}

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	ShelvePlan& plan = *received;
	Array<DepotSubmitFile> files;
	files.Reserve(plan.Files.Size());

	for (SubmitFile& shelved : plan.Files)
	{
		CR_TRY(permissions.Check(workspace->StreamRoot.View(), shelved.Record.StreamPath.View(), EPathAccess::Write));

		if (!shelved.Record.MoveSource.IsEmpty())
		{
			CR_TRY(permissions.Check(workspace->StreamRoot.View(), shelved.Record.MoveSource.View(), EPathAccess::Write));
		}

		DepotSubmitFile& file = files.EmplaceBack();
		file.Path = std::move(shelved.Record.StreamPath);
		file.Action = shelved.Record.Action;
		file.BaseChange = shelved.Record.BaseChange;
		file.Type = shelved.Record.Type;
		file.Content = shelved.Record.ContentId;
		file.Size = shelved.Record.Size;
		file.MoveSource = std::move(shelved.Record.MoveSource);
		file.Chunks = std::move(shelved.Chunks);
	}

	DepotShelvePlan depot_plan;
	depot_plan.Workspace = workspace->Id;
	depot_plan.User = session.GetUser();
	depot_plan.Change = plan.Change;
	depot_plan.Files = Span<const DepotSubmitFile>(files.Data(), files.Size());

	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotShelvePrepareResult prepared, depot.PrepareShelveContents(depot_plan));

	if (!prepared.MissingChunks.IsEmpty())
	{
		CR_TRY(SendShelveFilesResponse(
			session.GetStream(),
			request.Header.RequestId,
			false,
			plan.Change,
			0,
			0,
			0,
			prepared.MissingChunks));

		return {};
	}

	Array<DepotVerifiedContent> verified_updates;
	verified_updates.Reserve(prepared.UnverifiedContents.Size());

	for (const ChunkedContent& content : prepared.UnverifiedContents)
	{
		EStoredContentCheck check = EStoredContentCheck::Mismatch;

		for (uint32 attempt = 0; attempt < 2; ++attempt)
		{
			CR_TRY_ASSIGN(
				check,
				CheckStoredContent(session.GetStore(), content, session.GetTasks(), session.GetContext().pStopping));

			if (check != EStoredContentCheck::MissingChunk)
			{
				break;
			}

			Array<ContentHash> missing;
			HashSet<ContentHash> seen;

			for (const ContentChunk& chunk : content.Chunks)
			{
				CR_TRY_ASSIGN(const bool has, session.GetStore().Has(chunk.Hash));

				if (!has && seen.Insert(chunk.Hash))
				{
					missing.PushBack(chunk.Hash);
				}
			}

			if (!missing.IsEmpty())
			{
				CR_TRY(SendShelveFilesResponse(
					session.GetStream(),
					request.Header.RequestId,
					false,
					plan.Change,
					0,
					0,
					0,
					missing));

				return {};
			}
		}

		if (check == EStoredContentCheck::MissingChunk)
		{
			return CR_MAKE_DEPOT_ERROR(
				MissingChunks,
				"The chunks of content {} were not all available when verifying the shelf",
				content.Id);
		}

		verified_updates.PushBack(DepotVerifiedContent{&content, check == EStoredContentCheck::Matches});
	}

	if (!verified_updates.IsEmpty())
	{
		CR_TRY(depot.SetVerifiedContents(Span<const DepotVerifiedContent>(verified_updates.Data(), verified_updates.Size())));
	}

	CR_TRY(session.GetStore().Sync());
	CR_TRY_ASSIGN(const DepotShelveResult committed, depot.CommitShelve(depot_plan));
	CR_TRY(SendShelveFilesResponse(
		session.GetStream(),
		request.Header.RequestId,
		committed.bStored,
		committed.Change,
		committed.Time,
		committed.FileCount,
		committed.TotalBytes,
		committed.MissingChunks));

	return {};
}

DepotResult<> HandleListShelves(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListShelvesRequest list, DecodeRequest<ListShelvesRequest>(session, request));
	Depot& depot = session.GetDepot();

	Optional<UserId> owner;

	if (!list.UserName.IsEmpty())
	{
		DepotResult<DepotUser> found_user = depot.FindUser(list.UserName.View());

		if (!found_user.has_value())
		{
			if (found_user.error().Code() == EErrorCode::NotFound)
			{
				return SendResponse(session, request, ListShelvesResponse{});
			}

			return std::move(found_user.error());
		}

		owner = found_user->Id;
	}

	Optional<StreamId> stream;

	if (!list.Stream.IsEmpty())
	{
		CR_TRY_ASSIGN(const DepotStream found_stream, depot.FindStream(list.Stream.View()));
		stream = found_stream.Id;
	}

	CR_TRY_ASSIGN(const Array<DepotShelf> shelves, depot.ListShelves(owner, stream));
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	ListShelvesResponse response;

	for (const DepotShelf& shelf : shelves)
	{
		ShelfRecord record = MakeWireShelfRecord(shelf, list.DescriptionLimit);

		if (!permissions.HasUnrestrictedRead(shelf.StreamRoot.View()))
		{
			Array<DepotShelvedFile> files;
			DepotResult<DepotShelf> described = depot.DescribeShelf(shelf.Change, files);

			if (!described.has_value())
			{
				if (described.error().Code() == EErrorCode::NotFound)
				{
					continue;
				}

				return std::move(described.error());
			}

			uint32 visible_count = 0;
			uint64 visible_bytes = 0;

			for (const DepotShelvedFile& file : files)
			{
				if (permissions.MayList(shelf.StreamRoot.View(), file.Path.View()))
				{
					++visible_count;
					visible_bytes += file.Size;
				}
			}

			if (!files.IsEmpty() && visible_count == 0)
			{
				continue;
			}

			record.FileCount = visible_count;
			record.TotalBytes = visible_bytes;
		}

		if (response.Shelves.Size() == kMaxShelfRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Shelves.Clear();
		}

		response.Shelves.PushBack(std::move(record));
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleDescribeShelf(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const DescribeShelfRequest describe, DecodeRequest<DescribeShelfRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseRequestPatterns(describe.Patterns, patterns));

	Depot& depot = session.GetDepot();
	Array<DepotShelvedFile> files;
	CR_TRY_ASSIGN(const DepotShelf shelf, depot.DescribeShelf(describe.Change, files));
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	uint32 visible_total = 0;
	uint64 visible_bytes = 0;
	Array<ShelvedFileRecord> matching;

	for (const DepotShelvedFile& file : files)
	{
		if (!permissions.MayList(shelf.StreamRoot.View(), file.Path.View()))
		{
			continue;
		}

		++visible_total;
		visible_bytes += file.Size;

		if (!MatchesAnyPattern(patterns, FoldPathCase(file.Path.View()).View()))
		{
			continue;
		}

		ShelvedFileRecord record = MakeWireShelvedFileRecord(file);

		if (!record.MoveSource.IsEmpty() && !permissions.MayList(shelf.StreamRoot.View(), record.MoveSource.View()))
		{
			record.MoveSource = String();
		}

		if (!record.MoveTarget.IsEmpty() && !permissions.MayList(shelf.StreamRoot.View(), record.MoveTarget.View()))
		{
			record.MoveTarget = String();
		}

		matching.PushBack(std::move(record));
	}

	if (!files.IsEmpty() && visible_total == 0)
	{
		return CR_MAKE_DEPOT_ERROR(
			PermissionDenied,
			"{} does not have read permission on any file in shelf {}",
			session.GetUserName(),
			describe.Change);
	}

	DescribeShelfResponse response;
	response.Shelf = MakeWireShelfRecord(shelf, 0);
	response.Shelf.FileCount = visible_total;
	response.Shelf.TotalBytes = visible_bytes;

	for (ShelvedFileRecord& record : matching)
	{
		if (response.Files.Size() == kMaxShelvedFileRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Files.Clear();
			response.Shelf = ShelfRecord();
		}

		response.Files.PushBack(std::move(record));
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleDeleteShelf(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const DeleteShelfRequest remove, DecodeRequest<DeleteShelfRequest>(session, request));
	Array<PathPattern> patterns;
	CR_TRY(ParseRequestPatterns(remove.Patterns, patterns));

	CR_TRY_ASSIGN(
		const DepotDeleteShelfResult deleted,
		session.GetDepot().DeleteShelf(remove.Change, session.GetUser(), session.IsAdmin(), patterns));

	DeleteShelfResponse response;
	response.bDeleted = deleted.bDeleted;
	response.FilesRemoved = deleted.FilesRemoved;
	response.FilesRemaining = deleted.FilesRemaining;

	return SendResponse(session, request, response);
}

DepotResult<> HandleUnshelveFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const SessionWorkspace* workspace, RequireWorkspace(session));
	CR_TRY_ASSIGN(const UnshelveFilesRequest unshelve, DecodeRequest<UnshelveFilesRequest>(session, request));

	Depot& depot = session.GetDepot();
	Array<DepotShelvedFile> shelf_files;
	CR_TRY_ASSIGN(const DepotShelf shelf, depot.DescribeShelf(unshelve.ShelfChange, shelf_files));
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));

	Array<DepotUnshelveEntry> entries;
	entries.Reserve(unshelve.Files.Size());

	for (const UnshelveFileEntry& entry : unshelve.Files)
	{
		CR_TRY(permissions.Check(shelf.StreamRoot.View(), entry.StreamPath.View(), EPathAccess::Read));
		CR_TRY(permissions.Check(workspace->StreamRoot.View(), entry.StreamPath.View(), EPathAccess::Write));
		entries.PushBack(DepotUnshelveEntry{entry.StreamPath, entry.HaveChange});
	}

	CR_TRY_ASSIGN(
		const Array<DepotUnshelveFile> results,
		depot.UnshelveFiles(
			workspace->Id,
			session.GetUser(),
			unshelve.ShelfChange,
			unshelve.TargetChange,
			unshelve.bForce,
			entries));

	UnshelveFilesResponse response;
	response.Files.Reserve(results.Size());

	for (const DepotUnshelveFile& file : results)
	{
		UnshelveFileResult& wire = response.Files.EmplaceBack();
		wire.Opened = MakeWireOpenedRecord(file.Opened, session);
		wire.Outcome = file.Outcome;
		wire.TargetBase = file.TargetBase;
		wire.ContentId = file.Content;
		wire.Size = file.Size;
		wire.ChangesBetween = file.ChangesBetween;
		wire.RefusalDetail = TruncateUtf8(file.RefusalDetail.View(), kMaxUnshelveRefusalDetailSize);
	}

	return SendResponse(session, request, response);
}

} // namespace CR

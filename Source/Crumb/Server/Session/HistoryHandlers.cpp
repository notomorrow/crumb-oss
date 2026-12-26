// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/RevisionSpec.hpp>
#include <Crumb/Common/Depot/WorkspaceView.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Session/ServerPermissions.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr uint32 kChangesPerRead = 256;

struct RequestFilter
{
	Optional<WorkspaceView> View;
	Array<PathPattern> Patterns;

	DepotFileFilter MakeFilter() const
	{
		DepotFileFilter filter;
		filter.pView = View.HasValue() ? &*View : nullptr;
		filter.Patterns = Span<const PathPattern>(Patterns.Data(), Patterns.Size());

		return filter;
	}
};

DepotResult<> ParseFilter(Span<const String> view_lines, Span<const String> patterns, RequestFilter& out_filter)
{
	if (!view_lines.IsEmpty())
	{
		Array<StringView> lines;
		lines.Reserve(view_lines.Size());

		for (const String& line : view_lines)
		{
			lines.PushBack(line.View());
		}

		Result<WorkspaceView> view = WorkspaceView::Parse(lines);

		if (!view.has_value())
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The view can't be read: {}", view.error().Message());
		}

		out_filter.View = std::move(*view);
	}

	out_filter.Patterns.Reserve(patterns.Size());

	for (const String& text : patterns)
	{
		Result<PathPattern> pattern = PathPattern::Parse(text.View());

		if (!pattern.has_value())
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The pattern {} can't be read: {}", text, pattern.error().Message());
		}

		out_filter.Patterns.PushBack(std::move(*pattern));
	}

	return {};
}

DepotResult<ChangeId> ResolveChange(Depot& depot, ChangeId change)
{
	if (change != kHeadChange)
	{
		return change;
	}

	return depot.GetLatestChange();
}

template <typename T>
class FileRecordFrames
{
public:
	FileRecordFrames(ServerSession& session, const Frame& request, T& frame)
		: mSession(session), mRequest(request), mFrame(frame)
	{
	}

	Result<> Add(FileRecord&& record)
	{
		if (mFrame.Files.Size() == kMaxFileRecordsPerFrame)
		{
			DepotResult<> sent = SendResponseFrame(mSession, mRequest, mFrame, true);

			if (!sent.has_value())
			{
				return Error(std::move(sent.error()));
			}

			mFrame.Files.Clear();
		}

		mFrame.Files.PushBack(std::move(record));

		return {};
	}

	DepotResult<> Finish()
	{
		return SendResponse(mSession, mRequest, mFrame);
	}

private:
	ServerSession& mSession;
	const Frame& mRequest;
	T& mFrame;
};

DepotResult<FileRecord> FindRemovingRecord(Depot& depot, StreamId stream, const RevisionQuery& query)
{
	FileRecord record;
	record.StreamPath = query.StreamPath;
	record.Action = EFileAction::Delete;

	Optional<ChangeId> up_to;

	if (query.Number == 0 && query.AtChange != kHeadChange)
	{
		up_to = query.AtChange;
	}

	const uint32 count = query.Number == 0 ? 1 : Depot::kAllRows;
	DepotResult<Array<DepotLogEntry>> entries = depot.GetFileLog(stream, query.StreamPath.View(), count, up_to);

	if (!entries.has_value())
	{
		if (entries.error().Code() != EErrorCode::NotFound)
		{
			return std::move(entries.error());
		}

		return record;
	}

	for (const DepotLogEntry& entry : *entries)
	{
		if (query.Number != 0 && entry.Revision.Number != query.Number)
		{
			continue;
		}

		if (IsRemovingAction(entry.Revision.Action))
		{
			record = MakeFileRecord(entry.Revision);
		}

		break;
	}

	return record;
}

} // namespace

DepotResult<> HandleListFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListFilesRequest list, DecodeRequest<ListFilesRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(list.Stream.View()));
	RequestFilter filter;
	CR_TRY(ParseFilter(list.View, list.Patterns, filter));
	CR_TRY_ASSIGN(const ChangeId change, ResolveChange(depot, list.Change));

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const bool unrestricted_read = permissions.HasUnrestrictedRead(stream.Root.View());
	const String folded_root = unrestricted_read ? String() : FoldPathCase(stream.Root.View());

	ListFilesResponse response;
	response.Change = change;
	FileRecordFrames frames(session, request, response);

	CR_TRY(depot.ForEachFileAt(
		stream.Id,
		change,
		filter.MakeFilter(),
		[&](const DepotRevision& revision) -> Result<> {
			if (!unrestricted_read && !permissions.MayListWithFoldedRoot(folded_root.View(), revision.Path.View()))
			{
				return {};
			}

			return frames.Add(MakeFileRecord(revision));
		},
		list.bIncludeDeleted));

	return frames.Finish();
}

DepotResult<> HandleListChangedFiles(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListChangedFilesRequest list, DecodeRequest<ListChangedFilesRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(list.Stream.View()));
	RequestFilter filter;
	CR_TRY(ParseFilter(list.View, list.Patterns, filter));
	CR_TRY_ASSIGN(const ChangeId to, ResolveChange(depot, list.ToChange));

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const bool unrestricted_read = permissions.HasUnrestrictedRead(stream.Root.View());
	const String folded_root = unrestricted_read ? String() : FoldPathCase(stream.Root.View());

	ListChangedFilesResponse response;
	response.ToChange = to;
	FileRecordFrames frames(session, request, response);

	CR_TRY(depot.ForEachFileBetween(
		stream.Id,
		list.FromChange,
		to,
		filter.MakeFilter(),
		EDepotFileOrder::ByFoldedPath,
		[&](const DepotRevision& revision) -> Result<> {
			if (!unrestricted_read && !permissions.MayListWithFoldedRoot(folded_root.View(), revision.Path.View()))
			{
				return {};
			}

			return frames.Add(MakeFileRecord(revision));
		}));

	return frames.Finish();
}

DepotResult<> HandleListChanges(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ListChangesRequest list, DecodeRequest<ListChangesRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(list.Stream.View()));
	RequestFilter filter;
	CR_TRY(ParseFilter({}, list.Patterns, filter));
	CR_TRY_ASSIGN(const ChangeId latest, depot.GetLatestChange());

	if (list.UpTo != kHeadChange && list.UpTo > latest)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", list.UpTo, latest);
	}

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const bool check_change_files = !permissions.HasUnrestrictedRead(stream.Root.View());
	const String folded_root = check_change_files ? FoldPathCase(stream.Root.View()) : String();

	Optional<ChangeId> before;

	if (list.UpTo != kHeadChange)
	{
		before = ChangeId(static_cast<uint64>(list.UpTo) + 1);
	}

	DepotChangeFilter change_filter;
	change_filter.UserName = list.UserName.View();
	change_filter.WorkspaceName = list.WorkspaceName.View();
	change_filter.DescriptionFilter = list.DescriptionFilter.View();
	change_filter.AfterTime = list.AfterTime;
	change_filter.BeforeTime = list.BeforeTime;
	const bool has_change_filter = !change_filter.UserName.IsEmpty() || !change_filter.WorkspaceName.IsEmpty() ||
	                               !change_filter.DescriptionFilter.IsEmpty() || change_filter.AfterTime != 0 ||
	                               change_filter.BeforeTime != 0;

	ListChangesResponse response;
	uint64 listed = 0;

	while (list.MaxChanges == 0 || listed < list.MaxChanges)
	{
		uint32 count = kChangesPerRead;

		if (list.MaxChanges != 0 && !check_change_files)
		{
			count = static_cast<uint32>(std::min<uint64>(count, list.MaxChanges - listed));
		}

		CR_TRY_ASSIGN(
			const Array<DepotChange> changes,
			depot.GetChanges(
				stream.Id,
				filter.MakeFilter(),
				count,
				before,
				has_change_filter ? &change_filter : nullptr));

		for (const DepotChange& change : changes)
		{
			if (list.MaxChanges != 0 && listed >= list.MaxChanges)
			{
				break;
			}

			if (check_change_files)
			{
				CR_TRY_ASSIGN(
					const bool has_readable,
					depot.ChangeHasMatchingFile(change.Id, [&](StringView, StringView folded) {
						bool pattern_matches = filter.Patterns.IsEmpty();

						for (const PathPattern& pattern : filter.Patterns)
						{
							if (pattern.MatchesFolded(folded))
							{
								pattern_matches = true;
								break;
							}
						}

						return pattern_matches && permissions.MayListFolded(folded_root.View(), folded);
					}));

				if (!has_readable)
				{
					continue;
				}
			}

			if (response.Changes.Size() == kMaxChangeRecordsPerFrame)
			{
				CR_TRY(SendResponseFrame(session, request, response, true));
				response.Changes.Clear();
			}

			response.Changes.PushBack(MakeChangeRecord(change, list.DescriptionLimit));
			++listed;
		}

		if (changes.Size() < count)
		{
			break;
		}

		before = changes.Back().Id;
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleDescribeChange(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const DescribeChangeRequest describe, DecodeRequest<DescribeChangeRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotChange change, depot.DescribeChangeHeader(describe.Change));

	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const bool unrestricted_read = permissions.HasUnrestrictedRead(change.StreamRoot.View());
	const String folded_root = unrestricted_read ? String() : FoldPathCase(change.StreamRoot.View());

	DescribeChangeResponse response;
	response.Change = MakeChangeRecord(change, 0);
	uint64 total_files = 0;
	uint64 visible_files = 0;

	CR_TRY(depot.DescribeChange(describe.Change, [&](const DepotRevision& revision) -> Result<> {
		++total_files;

		if (!unrestricted_read && !permissions.MayListWithFoldedRoot(folded_root.View(), revision.Path.View()))
		{
			return {};
		}

		++visible_files;

		if (response.Files.Size() == kMaxFileRecordsPerFrame)
		{
			DepotResult<> sent = SendResponseFrame(session, request, response, true);

			if (!sent.has_value())
			{
				return Error(std::move(sent.error()));
			}

			response.Files.Clear();
			response.Change = ChangeRecord();
		}

		response.Files.PushBack(MakeFileRecord(revision));

		return {};
	}));

	if (total_files > 0 && visible_files == 0)
	{
		return CR_MAKE_DEPOT_ERROR(
			PermissionDenied,
			"{} does not have read permission on any file in change {}",
			session.GetUserName(),
			describe.Change);
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleFileLog(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const FileLogRequest log, DecodeRequest<FileLogRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(log.Stream.View()));
	CR_TRY(CheckPathAccess(session, stream.Root.View(), log.StreamPath.View(), EPathAccess::Read));

	Optional<ChangeId> up_to;

	if (log.UpTo != kHeadChange)
	{
		up_to = log.UpTo;
	}

	const uint32 max_revisions = log.MaxRevisions == 0 ? Depot::kAllRows : log.MaxRevisions;
	CR_TRY_ASSIGN(const Array<DepotLogEntry> entries, depot.GetFileLog(stream.Id, log.StreamPath.View(), max_revisions, up_to));

	FileLogResponse response;

	if (!entries.IsEmpty())
	{
		response.File = entries[0].Revision.File;
	}

	for (const DepotLogEntry& entry : entries)
	{
		if (response.Revisions.Size() == kMaxRevisionRecordsPerFrame)
		{
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Revisions.Clear();
		}

		RevisionRecord& record = response.Revisions.EmplaceBack();
		const FileRecord file = MakeFileRecord(entry.Revision);
		const ChangeRecord header = MakeChangeRecord(entry.Change, log.DescriptionLimit);
		record.Revision = entry.Revision.Number;
		record.Change = entry.Revision.Change;
		record.Action = file.Action;
		record.Type = file.Type;
		record.ContentId = file.ContentId;
		record.Size = file.Size;
		record.UserName = header.UserName;
		record.WorkspaceName = header.WorkspaceName;
		record.Time = header.Time;
		record.Description = header.Description;

		if (!entry.Revision.SourcePath.IsEmpty())
		{
			record.SourcePath = Format("{}/{}", stream.Root, entry.Revision.SourcePath);

			if (entry.Revision.Change > ChangeId(1))
			{
				record.SourceChange = ChangeId(static_cast<uint64>(entry.Revision.Change) - 1);
			}
		}
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleUpdateChange(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const UpdateChangeRequest update, DecodeRequest<UpdateChangeRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const bool is_admin, depot.IsAdministrator(session.GetUser()));
	CR_TRY_ASSIGN(
		const DepotChange updated,
		depot.UpdateChangeDescription(update.Change, session.GetUser(), is_admin, update.Description.View()));

	UpdateChangeResponse response;
	response.Change = MakeChangeRecord(updated, 0);

	return SendResponse(session, request, response);
}

DepotResult<> HandleResolveRevisions(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const ResolveRevisionsRequest resolve, DecodeRequest<ResolveRevisionsRequest>(session, request));
	Depot& depot = session.GetDepot();
	CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(resolve.Stream.View()));
	CR_TRY_ASSIGN(const ChangeId latest, depot.GetLatestChange());
	CR_TRY_ASSIGN(const SessionPermissions permissions, SessionPermissions::Load(session));
	const String folded_root = FoldPathCase(stream.Root.View());

	for (const RevisionQuery& query : resolve.Queries)
	{
		CR_TRY(permissions.CheckWithFoldedRoot(
			stream.Root.View(),
			folded_root.View(),
			query.StreamPath.View(),
			EPathAccess::Read));

		if (query.Number == 0 && query.AtChange != kHeadChange && query.AtChange > latest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", query.AtChange, latest)
			    .WithPaths(Array<String>(1, query.StreamPath));
		}
	}

	ResolveRevisionsResponse response;
	response.Files.Reserve(resolve.Queries.Size());

	for (const RevisionQuery& query : resolve.Queries)
	{
		RevisionSelector selector;

		if (query.Number != 0)
		{
			selector = RevisionNumber{query.Number};
		}
		else if (query.AtChange == kHeadChange)
		{
			selector = RevisionHead{};
		}
		else
		{
			selector = RevisionAtChange{query.AtChange};
		}

		DepotResult<DepotRevision> revision = depot.ResolveRevision(stream.Id, query.StreamPath.View(), selector);

		if (revision.has_value())
		{
			response.Files.PushBack(MakeFileRecord(*revision));
			continue;
		}

		if (revision.error().Code() != EErrorCode::NotFound)
		{
			return std::move(revision.error());
		}

		CR_TRY_ASSIGN(FileRecord removed, FindRemovingRecord(depot, stream.Id, query));
		response.Files.PushBack(std::move(removed));
	}

	return SendResponse(session, request, response);
}

} // namespace CR

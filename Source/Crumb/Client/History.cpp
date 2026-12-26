// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/History.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/TextParsing.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kMaxRenameHops = 32;

StringView FirstLineOf(StringView text)
{
	StringView trimmed = text.Trimmed();
	const size_t newline = trimmed.Find('\n');

	if (newline != kInvalidIndex)
	{
		trimmed = trimmed.Substring(0, newline).Trimmed();
	}

	return trimmed;
}

Array<StringView> SplitLinesKeepText(StringView text)
{
	Array<StringView> lines;
	size_t start = 0;

	while (start < text.Size())
	{
		const size_t nl = text.Find('\n', start);

		if (nl == kInvalidIndex)
		{
			lines.PushBack(text.Substring(start));
			break;
		}

		size_t end = nl;

		if (end > start && text[end - 1] == '\r')
		{
			--end;
		}

		lines.PushBack(text.Substring(start, end - start));
		start = nl + 1;
	}

	return lines;
}

ClientResult<String> ReadRevisionText(Connection& connection, ChunkCache* cache, const ContentHash& content_id, uint64 size)
{
	String text;
	text.Reserve(static_cast<size_t>(size));
	CR_TRY(ReadContent(connection, cache, content_id, size, [&](ConstByteView bytes) -> Result<> {
		text.Append(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

		return {};
	}));

	return text;
}

ClientResult<Array<FileRecord>> ResolveAllHistoryRevisions(
	Connection& connection,
	StringView stream,
	Span<const RevisionQuery> queries)
{
	Array<FileRecord> records;
	records.Reserve(queries.Size());

	for (size_t start = 0; start < queries.Size(); start += kMaxRevisionQueriesPerRequest)
	{
		ResolveRevisionsRequest request;
		request.Stream = stream;

		for (size_t index = start; index < std::min(queries.Size(), start + kMaxRevisionQueriesPerRequest); ++index)
		{
			request.Queries.PushBack(queries[index]);
		}

		CR_TRY_ASSIGN(ResolveRevisionsResponse response, connection.Request<ResolveRevisionsResponse>(request));

		if (response.Files.Size() != request.Queries.Size())
		{
			return RemoteError(CR_MAKE_ERROR("ResolveRevisions answered {} of {} queries", response.Files.Size(), request.Queries.Size()));
		}

		for (FileRecord& record : response.Files)
		{
			records.PushBack(std::move(record));
		}
	}

	return records;
}

} // namespace

ClientResult<Array<ChangeRecord>> GetLog(Workspace& workspace, Connection& connection, const LogOptions& options)
{
	Array<String> patterns;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(patterns, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));
	}

	Array<ChangeRecord> changes;

	auto fill_request = [&](ListChangesRequest& request) {
		request.Stream = workspace.GetConfig().Stream;
		request.UpTo = options.UpTo;
		request.MaxChanges = options.MaxChanges;
		request.DescriptionLimit = options.DescriptionLimit;
		request.UserName = options.UserName;
		request.WorkspaceName = options.WorkspaceName;
		request.DescriptionFilter = options.DescriptionFilter;
		request.AfterTime = options.AfterTime;
		request.BeforeTime = options.BeforeTime;
	};

	if (patterns.Size() <= kMaxPatternsPerRequest)
	{
		ListChangesRequest request;
		fill_request(request);
		request.Patterns = std::move(patterns);
		CR_TRY(connection.RequestStream<ListChangesResponse>(request, [&](ListChangesResponse&& frame) -> Result<> {
			for (ChangeRecord& change : frame.Changes)
			{
				changes.PushBack(std::move(change));
			}

			return {};
		}));

		return changes;
	}

	HashSet<ChangeId> seen;

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		const size_t end = std::min(patterns.Size(), start + kMaxPatternsPerRequest);
		ListChangesRequest request;
		fill_request(request);
		request.Patterns.Reserve(end - start);

		for (size_t index = start; index < end; ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		CR_TRY(connection.RequestStream<ListChangesResponse>(request, [&](ListChangesResponse&& frame) -> Result<> {
			for (ChangeRecord& change : frame.Changes)
			{
				if (seen.Insert(change.Change))
				{
					changes.PushBack(std::move(change));
				}
			}

			return {};
		}));
	}

	std::sort(changes.begin(), changes.end(), [](const ChangeRecord& left, const ChangeRecord& right) {
		return left.Change > right.Change;
	});

	if (options.MaxChanges != 0 && changes.Size() > options.MaxChanges)
	{
		changes.Resize(options.MaxChanges);
	}

	return changes;
}

ClientResult<ChangeDescription> DescribeChange(Connection& connection, ChangeId change)
{
	DescribeChangeRequest request;
	request.Change = change;
	ChangeDescription description;
	bool first = true;
	CR_TRY(connection.RequestStream<DescribeChangeResponse>(request, [&](DescribeChangeResponse&& frame) -> Result<> {
		if (first)
		{
			description.Change = std::move(frame.Change);
			first = false;
		}

		for (FileRecord& file : frame.Files)
		{
			description.Files.PushBack(std::move(file));
		}

		return {};
	}));

	return description;
}

ClientResult<ChangeRecord> UpdateChangeDescription(
	Connection& connection,
	ChangeId change,
	StringView description)
{
	UpdateChangeRequest request;
	request.Change = change;
	request.Description = description;
	CR_TRY_ASSIGN(const UpdateChangeResponse response, connection.Request<UpdateChangeResponse>(request));

	return response.Change;
}

ClientResult<Array<FileLogEntry>> GetFileLog(
	Workspace& workspace,
	Connection& connection,
	const FileLogOptions& options)
{
	const String stream = options.Stream.IsEmpty() ? workspace.GetConfig().Stream : options.Stream;
	Array<FileLogEntry> entries;
	HashSet<String> seen;
	String current_path = options.StreamPath;
	ChangeId from = options.UpTo;

	for (size_t hop = 0; hop <= kMaxRenameHops && seen.Insert(FoldPathCase(current_path.View())); ++hop)
	{
		FileLogRequest request;
		request.Stream = stream;
		request.StreamPath = current_path;
		request.UpTo = from;
		request.MaxRevisions = options.MaxRevisions;
		request.DescriptionLimit = options.DescriptionLimit;

		Array<RevisionRecord> revisions;
		ClientResult<size_t> read = connection.RequestStream<FileLogResponse>(request, [&](FileLogResponse&& frame) -> Result<> {
			for (RevisionRecord& revision : frame.Revisions)
			{
				revisions.PushBack(std::move(revision));
			}

			return {};
		});

		if (!read)
		{
			if (read.error().Code() == EErrorCode::NotFound && !entries.IsEmpty())
			{
				break;
			}

			return std::unexpected(std::move(read.error()));
		}

		String next_source;
		ChangeId next_change = {};

		for (RevisionRecord& revision : revisions)
		{
			if (next_source.IsEmpty() && revision.Action == EFileAction::MoveAdd && !revision.SourcePath.IsEmpty())
			{
				if (Result<DepotPath> parsed = DepotPath::Parse(revision.SourcePath.View()); parsed)
				{
					if (FoldPathCase(parsed->StreamRoot()) == FoldPathCase(stream.View()) &&
					    FoldPathCase(parsed->StreamPath()) != FoldPathCase(current_path.View()))
					{
						next_source = parsed->StreamPath();
						next_change = revision.SourceChange != ChangeId(0)
							? revision.SourceChange
							: (revision.Change > ChangeId(1) ? ChangeId(static_cast<uint64>(revision.Change) - 1) : ChangeId(0));
					}
				}
			}

			entries.PushBack(FileLogEntry{current_path, std::move(revision)});
		}

		if (next_source.IsEmpty() || next_change == ChangeId(0) ||
		    (options.MaxRevisions != 0 && entries.Size() >= options.MaxRevisions))
		{
			break;
		}

		current_path = std::move(next_source);
		from = next_change;
	}

	std::sort(entries.begin(), entries.end(), [](const FileLogEntry& left, const FileLogEntry& right) {
		return left.Revision.Change > right.Revision.Change;
	});

	if (options.MaxRevisions != 0 && entries.Size() > options.MaxRevisions)
	{
		entries.Resize(options.MaxRevisions);
	}

	return entries;
}

ClientResult<AnnotateResult> AnnotateFile(
	Workspace& workspace,
	Connection& connection,
	StringView path,
	StringView current_folder,
	ChangeId up_to)
{
	CR_TRY_ASSIGN(const String stream_path, workspace.ResolveStreamPath(path, current_folder));
	FileLogOptions log_options;
	log_options.StreamPath = stream_path;
	log_options.UpTo = up_to;
	CR_TRY_ASSIGN(Array<FileLogEntry> log, GetFileLog(workspace, connection, log_options));

	if (log.IsEmpty())
	{
		return RemoteError(EErrorCode::NotFound, Format("{} has no revisions", stream_path));
	}

	AnnotateResult result;
	result.StreamPath = stream_path;
	result.AtChange = log[0].Revision.Change;

	if (log[0].Revision.Type.Base == EFileTypeBase::Binary)
	{
		result.bBinary = true;

		return result;
	}

	if (IsRemovingAction(log[0].Revision.Action))
	{
		return result;
	}

	size_t oldest_live = 0;

	for (size_t index = 0; index < log.Size(); ++index)
	{
		if (IsRemovingAction(log[index].Revision.Action))
		{
			break;
		}

		oldest_live = index;
	}

	Array<size_t> live_indices;
	live_indices.Reserve(oldest_live + 1);

	for (size_t index = 0; index <= oldest_live; ++index)
	{
		const RevisionRecord& rev = log[index].Revision;

		if (!rev.ContentId.IsZero() && rev.Type.Base != EFileTypeBase::Binary)
		{
			live_indices.PushBack(index);
		}
	}

	if (live_indices.IsEmpty())
	{
		return result;
	}

	ChunkCache own_cache;
	CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize));

	const RevisionRecord& head_rev = log[live_indices[0]].Revision;
	CR_TRY_ASSIGN(String curr_text, ReadRevisionText(connection, &own_cache, head_rev.ContentId, head_rev.Size));
	NormalizeLineEndingsInPlace(curr_text);
	const Array<StringView> head_views = SplitLinesKeepText(curr_text.View());

	if (head_views.IsEmpty())
	{
		return result;
	}

	constexpr uint32 kNoOwner = ~uint32(0);
	result.Lines.Reserve(head_views.Size());
	Array<uint32> line_owner;
	line_owner.Resize(head_views.Size());

	for (size_t index = 0; index < head_views.Size(); ++index)
	{
		result.Lines.PushBack(AnnotatedLine{
			static_cast<uint32>(index + 1),
			ChangeId(0),
			String(),
			0,
			String(),
			String(head_views[index])});
		line_owner[index] = static_cast<uint32>(index);
	}

	auto blame_line = [&](uint32 result_index, const RevisionRecord& rev, StringView summary) {
		AnnotatedLine& line = result.Lines[result_index];
		line.Change = rev.Change;
		line.UserName = rev.UserName;
		line.Time = rev.Time;
		line.Summary = summary;
	};

	size_t unblamed = head_views.Size();

	for (size_t step = 0; step + 1 < live_indices.Size() && unblamed > 0; ++step)
	{
		const RevisionRecord& newer_rev = log[live_indices[step]].Revision;
		const RevisionRecord& older_rev = log[live_indices[step + 1]].Revision;
		const String newer_summary(FirstLineOf(newer_rev.Description.View()));

		CR_TRY_ASSIGN(String prev_text, ReadRevisionText(connection, &own_cache, older_rev.ContentId, older_rev.Size));
		NormalizeLineEndingsInPlace(prev_text);
		const size_t prev_line_count = SplitLinesKeepText(prev_text.View()).Size();
		const Array<DiffEdit> edits = DiffText(prev_text.View(), curr_text.View());

		Array<uint32> prev_owner(prev_line_count, kNoOwner);
		size_t old_pos = 0;
		size_t new_pos = 0;

		auto map_unchanged = [&](size_t count) {
			for (size_t k = 0; k < count && old_pos < prev_owner.Size() && new_pos < line_owner.Size(); ++k)
			{
				prev_owner[old_pos++] = line_owner[new_pos++];
			}
		};

		for (const DiffEdit& edit : edits)
		{
			if (edit.OtherStart > new_pos)
			{
				map_unchanged(edit.OtherStart - new_pos);
			}

			old_pos = edit.BaseStart + edit.BaseCount;

			for (size_t k = 0; k < edit.OtherCount && new_pos < line_owner.Size(); ++k)
			{
				const uint32 owner = line_owner[new_pos++];

				if (owner != kNoOwner)
				{
					blame_line(owner, newer_rev, newer_summary.View());
					--unblamed;
				}
			}
		}

		if (new_pos < line_owner.Size())
		{
			map_unchanged(line_owner.Size() - new_pos);
		}

		curr_text = std::move(prev_text);
		line_owner = std::move(prev_owner);
	}

	if (unblamed > 0)
	{
		const RevisionRecord& oldest_rev = log[live_indices.Back()].Revision;
		const String oldest_summary(FirstLineOf(oldest_rev.Description.View()));

		for (const uint32 owner : line_owner)
		{
			if (owner != kNoOwner)
			{
				blame_line(owner, oldest_rev, oldest_summary.View());
			}
		}
	}

	return result;
}

ClientResult<UndoResult> UndoChange(
	Workspace& workspace,
	Connection& connection,
	const UndoOptions& options)
{
	if (options.Change == ChangeId(0) || options.Change == kHeadChange)
	{
		return RemoteError(Error(String("Specify a submitted change number to undo")));
	}

	CR_TRY_ASSIGN(const ChangeDescription described, DescribeChange(connection, options.Change));

	if (FoldPathCase(described.Change.Stream.View()) != FoldPathCase(workspace.GetConfig().Stream.View()))
	{
		return RemoteError(CR_MAKE_ERROR(
			"Change {} belongs to {}, not this workspace's stream {}",
			options.Change,
			described.Change.Stream,
			workspace.GetConfig().Stream));
	}

	Array<PathPattern> filters;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(const Array<String> texts, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));

		for (const String& text : texts)
		{
			CR_TRY_ASSIGN(PathPattern parsed, PathPattern::Parse(text.View()));
			filters.PushBack(std::move(parsed));
		}
	}

	auto matches_filter = [&](StringView path) {
		if (filters.IsEmpty())
		{
			return true;
		}

		for (const PathPattern& pattern : filters)
		{
			if (pattern.Matches(path))
			{
				return true;
			}
		}

		return false;
	};

	UndoResult result;
	result.UndoneChange = options.Change;
	const ChangeId prev_change = options.Change > ChangeId(1) ? ChangeId(static_cast<uint64>(options.Change) - 1) : ChangeId(0);

	Array<const FileRecord*> matched;

	for (const FileRecord& file : described.Files)
	{
		if (matches_filter(file.StreamPath.View()))
		{
			matched.PushBack(&file);
		}
	}

	Array<UndoFileResult> slots;
	slots.Resize(matched.Size());
	Array<bool> emit;
	emit.Resize(matched.Size(), false);

	Array<size_t> delete_slots;
	Array<size_t> restore_slots;
	Array<size_t> rollback_slots;
	Array<RevisionQuery> prev_queries;
	Array<size_t> restore_query_pos;
	Array<size_t> rollback_query_pos;

	for (size_t index = 0; index < matched.Size(); ++index)
	{
		const FileRecord& file = *matched[index];

		if (file.Action == EFileAction::Add || file.Action == EFileAction::Branch || file.Action == EFileAction::MoveAdd)
		{
			delete_slots.PushBack(index);
			emit[index] = true;
		}
		else if (file.Action == EFileAction::Delete || file.Action == EFileAction::MoveDelete)
		{
			if (prev_change == ChangeId(0))
			{
				continue;
			}

			restore_query_pos.PushBack(prev_queries.Size());
			restore_slots.PushBack(index);
			emit[index] = true;
			RevisionQuery query;
			query.StreamPath = file.StreamPath;
			query.AtChange = prev_change;
			prev_queries.PushBack(std::move(query));
		}
		else if (file.Action == EFileAction::Edit || file.Action == EFileAction::Integrate)
		{
			if (prev_change == ChangeId(0))
			{
				continue;
			}

			rollback_query_pos.PushBack(prev_queries.Size());
			rollback_slots.PushBack(index);
			emit[index] = true;
			RevisionQuery query;
			query.StreamPath = file.StreamPath;
			query.AtChange = prev_change;
			prev_queries.PushBack(std::move(query));
		}
	}

	if (!delete_slots.IsEmpty())
	{
		Array<String> delete_paths;
		delete_paths.Reserve(delete_slots.Size());

		for (const size_t slot : delete_slots)
		{
			delete_paths.PushBack(matched[slot]->StreamPath);
		}

		DeleteOptions del_opts;
		del_opts.Paths = Span<const String>(delete_paths.Data(), delete_paths.Size());
		del_opts.Change = options.TargetChange;
		ClientResult<OpeningResult> deleted = DeleteFiles(workspace, connection, del_opts);

		if (!deleted)
		{
			for (const size_t slot : delete_slots)
			{
				slots[slot] = UndoFileResult{matched[slot]->StreamPath, String("delete"), String(deleted.error().Message()), false};
			}
		}
		else
		{
			HashSet<String> opened_folded;
			HashMap<String, EErrorCode> refused_folded;

			for (const OpenedRecord& rec : deleted->Opened)
			{
				opened_folded.Insert(FoldPathCase(rec.StreamPath.View()));
			}

			for (const OpenedRecord& ref : deleted->Refused)
			{
				refused_folded.Insert(FoldPathCase(ref.StreamPath.View()), ref.Refusal);
			}

			for (const size_t slot : delete_slots)
			{
				const FileRecord& file = *matched[slot];
				const String folded = FoldPathCase(file.StreamPath.View());

				if (const auto refused = refused_folded.Find(folded); refused != refused_folded.end())
				{
					slots[slot] = UndoFileResult{file.StreamPath, String("delete"), Format("refused ({})", refused->Value), false};
				}
				else
				{
					slots[slot] = UndoFileResult{
						file.StreamPath,
						String("delete"),
						Format("undo {} of @{}", file.Action, options.Change),
						opened_folded.Contains(folded.View())};
				}
			}
		}
	}

	Array<FileRecord> prev_records;

	if (!prev_queries.IsEmpty())
	{
		CR_TRY_ASSIGN(
			prev_records,
			ResolveAllHistoryRevisions(
				connection,
				workspace.GetConfig().Stream.View(),
				Span<const RevisionQuery>(prev_queries.Data(), prev_queries.Size())));
	}

	Array<DownloadFile> downloads;
	Array<size_t> restore_ready_slots;
	Array<FileType> restore_ready_types;

	for (size_t idx = 0; idx < restore_slots.Size(); ++idx)
	{
		const size_t slot = restore_slots[idx];
		const FileRecord& file = *matched[slot];
		const FileRecord& prev = prev_records[restore_query_pos[idx]];

		if (prev.ContentId.IsZero())
		{
			slots[slot] = UndoFileResult{file.StreamPath, String("add"), String("no previous content available"), false};
			continue;
		}

		DownloadFile& dl = downloads.EmplaceBack();
		dl.StreamPath = file.StreamPath;
		dl.ContentId = prev.ContentId;
		dl.Size = prev.Size;
		dl.Type = prev.Type;
		dl.Type.Flags = dl.Type.Flags | EFileTypeFlags::Writable;
		restore_ready_slots.PushBack(slot);
		restore_ready_types.PushBack(prev.Type);
	}

	Array<size_t> rollback_checkout_slots;
	Array<size_t> rollback_checkout_queries;
	Array<String> rollback_checkout_paths;

	for (size_t idx = 0; idx < rollback_slots.Size(); ++idx)
	{
		const size_t slot = rollback_slots[idx];
		const FileRecord& file = *matched[slot];
		const FileRecord& prev = prev_records[rollback_query_pos[idx]];

		if (prev.ContentId.IsZero())
		{
			slots[slot] = UndoFileResult{file.StreamPath, String("edit"), String("no previous content available"), false};
			continue;
		}

		rollback_checkout_slots.PushBack(slot);
		rollback_checkout_queries.PushBack(rollback_query_pos[idx]);
		rollback_checkout_paths.PushBack(file.StreamPath);
	}

	if (!rollback_checkout_slots.IsEmpty())
	{
		CheckoutOptions co_opts;
		co_opts.Paths = Span<const String>(rollback_checkout_paths.Data(), rollback_checkout_paths.Size());
		co_opts.Change = options.TargetChange;
		co_opts.bSyncFirst = true;
		co_opts.Transfer = options.Transfer;
		ClientResult<CheckoutResult> checked = CheckoutFiles(workspace, connection, co_opts);

		if (!checked)
		{
			for (const size_t slot : rollback_checkout_slots)
			{
				slots[slot] = UndoFileResult{matched[slot]->StreamPath, String("edit"), String(checked.error().Message()), false};
			}
		}
		else
		{
			HashMap<String, EErrorCode> refused_folded;

			for (const OpenedRecord& ref : checked->Refused)
			{
				refused_folded.Insert(FoldPathCase(ref.StreamPath.View()), ref.Refusal);
			}

			for (size_t idx = 0; idx < rollback_checkout_slots.Size(); ++idx)
			{
				const size_t slot = rollback_checkout_slots[idx];
				const FileRecord& file = *matched[slot];
				const String folded = FoldPathCase(file.StreamPath.View());

				if (const auto refused = refused_folded.Find(folded); refused != refused_folded.end())
				{
					slots[slot] = UndoFileResult{file.StreamPath, String("edit"), Format("refused ({})", refused->Value), false};
					continue;
				}

				const FileRecord& prev = prev_records[rollback_checkout_queries[idx]];
				DownloadFile& dl = downloads.EmplaceBack();
				dl.StreamPath = file.StreamPath;
				dl.ContentId = prev.ContentId;
				dl.Size = prev.Size;
				dl.Type = prev.Type;
				dl.Type.Flags = dl.Type.Flags | EFileTypeFlags::Writable;
				slots[slot] = UndoFileResult{file.StreamPath, String("edit"), Format("rolled back to @{}", prev_change), true};
			}
		}
	}

	if (!downloads.IsEmpty())
	{
		ChunkCache own_cache;
		CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize));
		CR_TRY(DownloadFiles(
			workspace,
			connection,
			&own_cache,
			Span<const DownloadFile>(downloads.Data(), downloads.Size()),
			[](size_t, const PlacedFile&) -> Result<> {
				return {};
			},
			options.Transfer));
	}

	if (!restore_ready_slots.IsEmpty())
	{
		struct TypeGroup
		{
			FileType Type;
			Array<size_t> Slots;
			Array<String> Paths;
		};

		Array<TypeGroup> groups;

		for (size_t idx = 0; idx < restore_ready_slots.Size(); ++idx)
		{
			const FileType& type = restore_ready_types[idx];
			size_t found = groups.Size();

			for (size_t g = 0; g < groups.Size(); ++g)
			{
				if (groups[g].Type == type)
				{
					found = g;
					break;
				}
			}

			if (found == groups.Size())
			{
				TypeGroup& group = groups.EmplaceBack();
				group.Type = type;
			}

			groups[found].Slots.PushBack(restore_ready_slots[idx]);
			groups[found].Paths.PushBack(matched[restore_ready_slots[idx]]->StreamPath);
		}

		for (const TypeGroup& group : groups)
		{
			AddFilesOptions add_opts;
			add_opts.Paths = Span<const String>(group.Paths.Data(), group.Paths.Size());
			add_opts.Type = group.Type;
			add_opts.Change = options.TargetChange;
			add_opts.pTasks = options.Transfer.pTasks;
			ClientResult<AddFilesResult> added = AddFiles(workspace, connection, add_opts);

			if (!added)
			{
				for (const size_t slot : group.Slots)
				{
					slots[slot] = UndoFileResult{matched[slot]->StreamPath, String("add"), String(added.error().Message()), false};
				}
			}
			else
			{
				HashSet<String> added_folded;

				for (const AddedFile& rec : added->Added)
				{
					added_folded.Insert(FoldPathCase(rec.StreamPath.View()));
				}

				for (const size_t slot : group.Slots)
				{
					const FileRecord& file = *matched[slot];
					slots[slot] = UndoFileResult{
						file.StreamPath,
						String("add"),
						Format("restored from @{}", prev_change),
						added_folded.Contains(FoldPathCase(file.StreamPath.View()).View())};
				}
			}
		}
	}

	for (size_t index = 0; index < slots.Size(); ++index)
	{
		if (emit[index])
		{
			result.Files.PushBack(std::move(slots[index]));
		}
	}

	return result;
}

ClientResult<StreamFiles> ListStreamFiles(Workspace& workspace, Connection& connection, const StreamFilesOptions& options)
{
	ListFilesRequest request;
	request.Stream = options.Stream.IsEmpty() ? workspace.GetConfig().Stream : options.Stream;
	request.Change = options.Change;
	request.bIncludeDeleted = options.bIncludeDeleted;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(request.Patterns, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));
	}

	StreamFiles listing;
	CR_TRY(connection.RequestStream<ListFilesResponse>(request, [&](ListFilesResponse&& frame) -> Result<> {
		listing.Change = frame.Change;

		for (FileRecord& file : frame.Files)
		{
			listing.Files.PushBack(std::move(file));
		}

		return {};
	}));

	return listing;
}

Result<ChangeId> ParseChangeNumber(StringView text)
{
	StringView digits = text.Trimmed();

	if (digits.StartsWith("@"))
	{
		digits = digits.Substring(1);
	}

	if (!digits.IsEmpty() && digits[0] == kPendingChangePrefix)
	{
		return CR_MAKE_ERROR("'{}' is a pending change, not a submitted change number", text);
	}

	uint64 number = 0;

	if (digits.IsEmpty() || digits[0] < '0' || digits[0] > '9' || !ParseIntegerText(digits, number) || number == 0)
	{
		return CR_MAKE_ERROR("'{}' is not a change number", text);
	}

	return ChangeId(number);
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Shelves.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/TextParsing.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>
#include <charconv>
#include <utility>

namespace CR {

namespace {

constexpr StringView kShelfResolvePrefix = "ShelfResolve:";
constexpr uint64 kLargeShelfChunkBytes = 4 * kMiB;

bool ParseU64(StringView text, uint64& out_value)
{
	if (text.IsEmpty())
	{
		return false;
	}

	const auto res = std::from_chars(text.Data(), text.Data() + text.Size(), out_value, 10);

	return res.ec == std::errc() && res.ptr == text.Data() + text.Size();
}

ClientResult<Array<OpenedRecord>> FetchOpenedInChange(Connection& connection, PendingChangeId change)
{
	ListOpenedRequest request;
	request.bOnlyChange = true;
	request.Change = change;
	Array<OpenedRecord> records;
	CR_TRY(connection.RequestStream<ListOpenedResponse>(request, [&](ListOpenedResponse&& frame) -> Result<> {
		for (OpenedRecord& record : frame.Files)
		{
			records.PushBack(std::move(record));
		}

		return {};
	}));

	return records;
}

ClientResult<ShelveFilesResult> SendShelveRequest(Connection& connection, const ShelvePlan& plan)
{
	const uint64 request_id = connection.NextRequestId();
	Result<> sent = SendShelveFiles(connection.GetStream(), request_id, plan);

	if (!sent)
	{
		connection.Close();

		return RemoteError(std::move(sent.error()));
	}

	return connection.Fail(ReceiveShelveFilesResponse(connection.GetStream(), request_id));
}

bool IsShelvedCaseOnlyMove(const ShelvedFileRecord& file)
{
	return file.Action == EFileAction::MoveAdd &&
	       !file.MoveSource.IsEmpty() &&
	       FoldPathCase(file.MoveSource.View()) == FoldPathCase(file.StreamPath.View());
}

} // namespace

String MakeShelfResolveTextKey(StringView stream_path)
{
	return Format("{}{}", kShelfResolvePrefix, FoldPathCase(stream_path));
}

String FormatPendingShelfResolve(const PendingShelfResolve& resolve)
{
	return Format(
		"{} {} {} {} {} {}",
		static_cast<uint64>(resolve.ShelfChange),
		static_cast<uint64>(resolve.BaseChange),
		static_cast<uint64>(resolve.TargetBase),
		resolve.ContentId,
		resolve.Size,
		resolve.Type);
}

Result<Optional<PendingShelfResolve>> LoadPendingShelfResolve(Workspace& workspace, StringView stream_path)
{
	CR_TRY_ASSIGN(const Optional<String> stored, workspace.GetHaveList().GetText(MakeShelfResolveTextKey(stream_path).View()));

	if (!stored.HasValue())
	{
		return Optional<PendingShelfResolve>();
	}

	Array<StringView> parts;
	StringView remaining = stored->View().Trimmed();

	while (!remaining.IsEmpty())
	{
		const size_t space = remaining.Find(' ');

		if (space == kInvalidIndex)
		{
			parts.PushBack(remaining);
			break;
		}

		parts.PushBack(remaining.Substring(0, space));
		remaining = remaining.Substring(space + 1).Trimmed();
	}

	if (parts.Size() != 6)
	{
		return CR_MAKE_ERROR("State.db holds a malformed shelf resolve entry for {}", stream_path);
	}

	uint64 shelf_num = 0;
	uint64 base_num = 0;
	uint64 target_num = 0;
	uint64 size = 0;

	if (!ParseU64(parts[0], shelf_num) ||
	    !ParseU64(parts[1], base_num) ||
	    !ParseU64(parts[2], target_num) ||
	    !ParseU64(parts[4], size))
	{
		return CR_MAKE_ERROR("State.db holds unreadable numbers in shelf resolve entry for {}", stream_path);
	}

	const Optional<ContentHash> content_id = ContentHash::TryParse(parts[3]);

	if (!content_id.HasValue())
	{
		return CR_MAKE_ERROR("State.db holds an invalid content hash in shelf resolve entry for {}", stream_path);
	}

	CR_TRY_ASSIGN(const FileType type, FileType::Parse(parts[5]));

	PendingShelfResolve resolve;
	resolve.ShelfChange = static_cast<PendingChangeId>(shelf_num);
	resolve.BaseChange = static_cast<ChangeId>(base_num);
	resolve.TargetBase = static_cast<ChangeId>(target_num);
	resolve.ContentId = *content_id;
	resolve.Size = size;
	resolve.Type = type;

	return Optional<PendingShelfResolve>(std::move(resolve));
}

ClientResult<ShelveResult> ShelveFiles(Workspace& workspace, Connection& connection, const ShelveOptions& options)
{
	CR_TRY_ASSIGN(const Array<OpenedRecord> opened_records, FetchOpenedInChange(connection, options.Change));

	if (opened_records.IsEmpty())
	{
		return RemoteError(Error(Format(
			"No files are opened in the {} pending change, so there is nothing to shelve",
			FormatPendingChangeId(options.Change))));
	}

	Array<PathPattern> patterns;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(const Array<String> pattern_texts, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));

		for (const String& text : pattern_texts)
		{
			CR_TRY_ASSIGN(PathPattern pattern, PathPattern::Parse(text.View()));
			patterns.PushBack(std::move(pattern));
		}
	}

	HashMap<String, size_t> opened_index;

	for (size_t index = 0; index < opened_records.Size(); ++index)
	{
		opened_index.Insert(FoldPathCase(opened_records[index].StreamPath.View()), index);
	}

	HashSet<size_t> selected_indices;

	for (size_t index = 0; index < opened_records.Size(); ++index)
	{
		const OpenedRecord& record = opened_records[index];
		const String folded = FoldPathCase(record.StreamPath.View());
		bool matched = patterns.IsEmpty();

		for (const PathPattern& pattern : patterns)
		{
			if (pattern.MatchesFolded(folded.View()))
			{
				matched = true;
				break;
			}
		}

		if (!matched)
		{
			continue;
		}

		selected_indices.Insert(index);

		if (record.Action == EFileAction::MoveAdd && !record.MoveSource.IsEmpty())
		{
			if (auto found = opened_index.Find(FoldPathCase(record.MoveSource.View())); found != opened_index.end())
			{
				selected_indices.Insert(found->Value);
			}
		}
		else if (record.Action == EFileAction::MoveDelete && !record.MoveTarget.IsEmpty())
		{
			if (auto found = opened_index.Find(FoldPathCase(record.MoveTarget.View())); found != opened_index.end())
			{
				selected_indices.Insert(found->Value);
			}
		}
	}

	if (selected_indices.IsEmpty())
	{
		return RemoteError(Error(Format(
			"None of the named files are opened in the {} pending change",
			FormatPendingChangeId(options.Change))));
	}

	Array<OpenedRecord> selected;
	selected.Reserve(selected_indices.Size());

	for (size_t index = 0; index < opened_records.Size(); ++index)
	{
		if (selected_indices.Contains(index))
		{
			selected.PushBack(opened_records[index]);
		}
	}

	ShelvePlan plan;
	Array<UploadSource> sources;
	Array<ShelvedFileRecord> shelved_records;
	shelved_records.Reserve(selected.Size());

	struct PreparedShelfFile
	{
		String LocalPath;
		ChunkedContent Chunked;
		Optional<Error> ChunkError;
		bool bHasContent = false;
	};

	Array<PreparedShelfFile> prepared;
	prepared.Resize(selected.Size());
	Array<uint32> small_indices;
	Array<uint32> large_indices;

	for (uint32 index = 0; index < selected.Size(); ++index)
	{
		const OpenedRecord& record = selected[index];

		if (!IsRemovingAction(record.Action))
		{
			CR_TRY_ASSIGN(prepared[index].LocalPath, workspace.ToLocalPath(record.StreamPath.View()));

			if (!FileExists(prepared[index].LocalPath.View()))
			{
				return RemoteError(CR_MAKE_ERROR("{} is opened for {} but is missing from disk", record.StreamPath, record.Action));
			}

			prepared[index].bHasContent = true;
			const Result<uint64> file_size = GetFileSize(prepared[index].LocalPath.View());

			if (file_size && *file_size >= kLargeShelfChunkBytes)
			{
				large_indices.PushBack(index);
			}
			else
			{
				small_indices.PushBack(index);
			}
		}
	}

	const ChunkerSettings& chunker_settings = connection.GetChunkerSettings();
	TaskSystem* tasks = options.Transfer.pTasks;

	auto chunk_index = [&](uint32 index, TaskSystem* inner_tasks) {
		Result<ChunkedContent> chunked =
			ChunkStoredForm(prepared[index].LocalPath.View(), selected[index].Type, chunker_settings, inner_tasks);

		if (chunked)
		{
			prepared[index].Chunked = std::move(*chunked);
		}
		else
		{
			prepared[index].ChunkError = std::move(chunked.error());
		}
	};

	if (tasks != nullptr && tasks->IsRunning() && small_indices.Size() >= 2)
	{
		tasks->ParallelForEach(static_cast<uint32>(small_indices.Size()), [&](uint32 pos) {
			chunk_index(small_indices[pos], nullptr);
		});
	}
	else
	{
		for (const uint32 index : small_indices)
		{
			chunk_index(index, tasks);
		}
	}

	for (const uint32 index : large_indices)
	{
		chunk_index(index, tasks);
	}

	for (size_t index = 0; index < selected.Size(); ++index)
	{
		const OpenedRecord& record = selected[index];
		PreparedShelfFile& item = prepared[index];

		if (item.ChunkError.HasValue())
		{
			return RemoteError(CR_MAKE_ERROR("{} can't be read: {}", record.StreamPath, item.ChunkError->Message()));
		}

		SubmitFile file;
		file.Record.StreamPath = record.StreamPath;
		file.Record.Action = record.Action;
		file.Record.BaseChange = record.BaseChange;
		file.Record.Type = record.Type;

		if (record.Action == EFileAction::MoveAdd)
		{
			file.Record.MoveSource = record.MoveSource;
		}

		if (item.bHasContent)
		{
			file.Record.ContentId = item.Chunked.Id;
			file.Record.Size = item.Chunked.Size;
			file.Chunks = std::move(item.Chunked.Chunks);

			UploadSource& source = sources.EmplaceBack();
			source.LocalPath = std::move(item.LocalPath);
			source.Type = record.Type;
			source.Chunks = file.Chunks;
		}

		ShelvedFileRecord& summary = shelved_records.EmplaceBack();
		summary.StreamPath = record.StreamPath;
		summary.Action = record.Action;
		summary.BaseChange = record.BaseChange;
		summary.Type = record.Type;
		summary.ContentId = file.Record.ContentId;
		summary.Size = file.Record.Size;
		summary.MoveSource = file.Record.MoveSource;
		summary.MoveTarget = record.MoveTarget;

		plan.Files.PushBack(std::move(file));
	}

	PendingChangeId target_change = options.Change;
	bool created_pending = false;

	if (target_change == kDefaultPendingChange)
	{
		CR_TRY_ASSIGN(const PendingChangeRecord created, CreatePendingChange(connection, options.Description.View()));
		target_change = created.Change;
		created_pending = true;

		Array<String> reopen_paths;
		reopen_paths.Reserve(selected.Size());

		for (const OpenedRecord& record : selected)
		{
			reopen_paths.PushBack(record.StreamPath);
		}

		for (size_t start = 0; start < reopen_paths.Size(); start += kMaxPatternsPerRequest)
		{
			ReopenFilesRequest reopen_req;
			reopen_req.bSetChange = true;
			reopen_req.Change = target_change;

			for (size_t index = start; index < std::min(reopen_paths.Size(), start + kMaxPatternsPerRequest); ++index)
			{
				reopen_req.Patterns.PushBack(reopen_paths[index]);
			}

			Array<OpenedRecord> reopened;
			CR_TRY(connection.RequestStream<ReopenFilesResponse>(reopen_req, [&](ReopenFilesResponse&& frame) -> Result<> {
				for (OpenedRecord& rec : frame.Files)
				{
					if (!rec.IsRefused())
					{
						reopened.PushBack(std::move(rec));
					}
				}

				return {};
			}));
			CR_TRY(RecordOpenedFiles(workspace, Span<const OpenedRecord>(reopened.Data(), reopened.Size())));
		}
	}

	plan.Change = target_change;

	ShelveResult result;
	result.Change = target_change;
	result.bCreatedPendingChange = created_pending;
	result.Files = std::move(shelved_records);

	if (!sources.IsEmpty())
	{
		CR_TRY_ASSIGN(
			result.Upload,
			UploadMissingChunks(connection, Span<const UploadSource>(sources.Data(), sources.Size()), options.Transfer));
	}

	for (uint32 attempt = 0;; ++attempt)
	{
		CR_TRY_ASSIGN(const ShelveFilesResult response, SendShelveRequest(connection, plan));

		if (response.bStored)
		{
			result.Time = response.Time;
			result.TotalShelfFiles = response.FileCount;
			result.TotalShelfBytes = response.TotalBytes;
			break;
		}

		if (response.Missing.IsEmpty() || attempt >= 1)
		{
			return RemoteError(EErrorCode::MissingChunks, "The server still lacks chunks needed to store the shelf");
		}

		CR_TRY_ASSIGN(
			const UploadStats extra,
			UploadChunks(
				connection,
				Span<const UploadSource>(sources.Data(), sources.Size()),
				Span<const ContentHash>(response.Missing.Data(), response.Missing.Size()),
				options.Transfer));
		result.Upload.ChunksSent += extra.ChunksSent;
		result.Upload.ChunksStored += extra.ChunksStored;
		result.Upload.RawBytes += extra.RawBytes;
		result.Upload.WireBytes += extra.WireBytes;
		result.Upload.Requests += extra.Requests;
		result.Upload.Connections = std::max(result.Upload.Connections, extra.Connections);
	}

	if (options.bRevert)
	{
		Array<String> revert_paths;
		revert_paths.Reserve(selected.Size());

		for (const OpenedRecord& record : selected)
		{
			revert_paths.PushBack(record.StreamPath);
		}

		RevertOptions revert_options;
		revert_options.Paths = Span<const String>(revert_paths.Data(), revert_paths.Size());
		revert_options.Change = target_change;
		revert_options.Transfer = options.Transfer;
		revert_options.pCache = options.pCache;

		CR_TRY_ASSIGN(RevertFilesResult reverted, RevertFiles(workspace, connection, revert_options));

		for (const RevertedFile& file : reverted.Reverted)
		{
			if (file.Action == EFileAction::Add)
			{
				(void)RemoveWorkspaceFile(workspace, file.StreamPath.View());
			}
		}

		result.Reverted = std::move(reverted.Reverted);
	}

	return result;
}

ClientResult<Array<ShelfRecord>> ListShelves(Connection& connection, const ListShelvesOptions& options)
{
	ListShelvesRequest request;
	request.UserName = options.UserName;
	request.Stream = options.Stream;
	request.DescriptionLimit = options.DescriptionLimit;

	Array<ShelfRecord> shelves;
	CR_TRY(connection.RequestStream<ListShelvesResponse>(request, [&](ListShelvesResponse&& frame) -> Result<> {
		for (ShelfRecord& shelf : frame.Shelves)
		{
			shelves.PushBack(std::move(shelf));
		}

		return {};
	}));

	return shelves;
}

ClientResult<ShelfDescription> DescribeShelf(Connection& connection, PendingChangeId change, Span<const String> patterns)
{
	if (patterns.Size() > kMaxPatternsPerRequest)
	{
		return RemoteError(CR_MAKE_ERROR("DescribeShelf takes at most {} patterns", kMaxPatternsPerRequest));
	}

	DescribeShelfRequest request;
	request.Change = change;
	request.Patterns.Reserve(patterns.Size());

	for (const String& pattern : patterns)
	{
		request.Patterns.PushBack(pattern);
	}

	ShelfDescription description;
	bool first = true;
	CR_TRY(connection.RequestStream<DescribeShelfResponse>(request, [&](DescribeShelfResponse&& frame) -> Result<> {
		if (first)
		{
			description.Shelf = std::move(frame.Shelf);
			first = false;
		}

		for (ShelvedFileRecord& file : frame.Files)
		{
			description.Files.PushBack(std::move(file));
		}

		return {};
	}));

	return description;
}

ClientResult<DeleteShelfResult> DeleteShelf(Connection& connection, PendingChangeId change, Span<const String> patterns)
{
	if (patterns.Size() > kMaxPatternsPerRequest)
	{
		return RemoteError(CR_MAKE_ERROR("DeleteShelf takes at most {} patterns", kMaxPatternsPerRequest));
	}

	DeleteShelfRequest request;
	request.Change = change;
	request.Patterns.Reserve(patterns.Size());

	for (const String& pattern : patterns)
	{
		request.Patterns.PushBack(pattern);
	}

	CR_TRY_ASSIGN(const DeleteShelfResponse response, connection.Request<DeleteShelfResponse>(request));

	DeleteShelfResult result;
	result.bDeleted = response.bDeleted;
	result.FilesRemoved = response.FilesRemoved;
	result.FilesRemaining = response.FilesRemaining;

	return result;
}

ClientResult<UnshelveResult> UnshelveFiles(Workspace& workspace, Connection& connection, const UnshelveOptions& options)
{
	CR_TRY_ASSIGN(const ShelfDescription shelf, DescribeShelf(connection, options.ShelfChange));

	if (FoldPathCase(shelf.Shelf.Stream.View()) != FoldPathCase(workspace.GetConfig().Stream.View()))
	{
		return RemoteError(
			EErrorCode::InvalidArgument,
			Format("Shelf {} is in stream {}, not this workspace's stream {}", options.ShelfChange, shelf.Shelf.Stream, workspace.GetConfig().Stream));
	}

	if (shelf.Files.IsEmpty())
	{
		return RemoteError(EErrorCode::NotFound, Format("Shelf {} has no files", options.ShelfChange));
	}

	Array<PathPattern> patterns;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(const Array<String> pattern_texts, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));

		for (const String& text : pattern_texts)
		{
			CR_TRY_ASSIGN(PathPattern pattern, PathPattern::Parse(text.View()));
			patterns.PushBack(std::move(pattern));
		}
	}

	HashMap<String, size_t> file_index;

	for (size_t index = 0; index < shelf.Files.Size(); ++index)
	{
		file_index.Insert(FoldPathCase(shelf.Files[index].StreamPath.View()), index);
	}

	HashSet<size_t> selected_indices;

	for (size_t index = 0; index < shelf.Files.Size(); ++index)
	{
		const ShelvedFileRecord& file = shelf.Files[index];
		const String folded = FoldPathCase(file.StreamPath.View());
		bool matched = patterns.IsEmpty();

		for (const PathPattern& pattern : patterns)
		{
			if (pattern.MatchesFolded(folded.View()))
			{
				matched = true;
				break;
			}
		}

		if (!matched)
		{
			continue;
		}

		selected_indices.Insert(index);

		if (file.Action == EFileAction::MoveAdd && !IsShelvedCaseOnlyMove(file))
		{
			if (auto found = file_index.Find(FoldPathCase(file.MoveSource.View())); found != file_index.end())
			{
				selected_indices.Insert(found->Value);
			}
		}
		else if (file.Action == EFileAction::MoveDelete && !file.MoveTarget.IsEmpty())
		{
			if (auto found = file_index.Find(FoldPathCase(file.MoveTarget.View())); found != file_index.end())
			{
				selected_indices.Insert(found->Value);
			}
		}
	}

	if (selected_indices.IsEmpty())
	{
		return RemoteError(EErrorCode::NotFound, Format("None of the named files are on shelf {}", options.ShelfChange));
	}

	Array<UnshelveFileEntry> all_entries;
	all_entries.Reserve(selected_indices.Size());
	Array<bool> queued(shelf.Files.Size());

	for (size_t i = 0; i < queued.Size(); ++i)
	{
		queued[i] = false;
	}

	auto make_entry = [&](const ShelvedFileRecord& sf) -> Result<UnshelveFileEntry> {
		UnshelveFileEntry entry;
		entry.StreamPath = sf.StreamPath;
		CR_TRY_ASSIGN(const Optional<HaveRow> have, workspace.GetHaveList().Find(sf.StreamPath.View()));

		if (have.HasValue())
		{
			entry.HaveChange = have->Change;
		}

		return entry;
	};

	for (size_t index = 0; index < shelf.Files.Size(); ++index)
	{
		if (!selected_indices.Contains(index) || queued[index])
		{
			continue;
		}

		queued[index] = true;
		const ShelvedFileRecord& sf = shelf.Files[index];
		CR_TRY_ASSIGN(UnshelveFileEntry first_entry, make_entry(sf));
		all_entries.PushBack(std::move(first_entry));

		if (sf.Action == EFileAction::MoveAdd && !IsShelvedCaseOnlyMove(sf))
		{
			if (auto found = file_index.Find(FoldPathCase(sf.MoveSource.View())); found != file_index.end() && !queued[found->Value])
			{
				queued[found->Value] = true;
				CR_TRY_ASSIGN(UnshelveFileEntry partner, make_entry(shelf.Files[found->Value]));
				all_entries.PushBack(std::move(partner));
			}
		}
		else if (sf.Action == EFileAction::MoveDelete && !sf.MoveTarget.IsEmpty())
		{
			if (auto found = file_index.Find(FoldPathCase(sf.MoveTarget.View())); found != file_index.end() && !queued[found->Value])
			{
				queued[found->Value] = true;
				CR_TRY_ASSIGN(UnshelveFileEntry partner, make_entry(shelf.Files[found->Value]));
				all_entries.PushBack(std::move(partner));
			}
		}
	}

	ChunkCache own_cache;
	ChunkCache* cache = options.pCache;

	UnshelveResult result;
	result.ShelfChange = options.ShelfChange;
	result.TargetChange = options.TargetChange;
	result.Files.Reserve(all_entries.Size());

	size_t cursor = 0;

	while (cursor < all_entries.Size())
	{
		size_t batch_end = std::min(all_entries.Size(), cursor + kMaxUnshelveFilesPerRequest);

		if (batch_end < all_entries.Size() && batch_end > cursor + 1)
		{
			auto last_it = file_index.Find(FoldPathCase(all_entries[batch_end - 1].StreamPath.View()));

			if (last_it != file_index.end())
			{
				const ShelvedFileRecord& last_sf = shelf.Files[last_it->Value];
				const bool has_partner =
					(last_sf.Action == EFileAction::MoveDelete && !last_sf.MoveTarget.IsEmpty()) ||
					(last_sf.Action == EFileAction::MoveAdd && !IsShelvedCaseOnlyMove(last_sf));

				if (has_partner)
				{
					const String partner_folded = last_sf.Action == EFileAction::MoveDelete
					                                  ? FoldPathCase(last_sf.MoveTarget.View())
					                                  : FoldPathCase(last_sf.MoveSource.View());

					if (FoldPathCase(all_entries[batch_end].StreamPath.View()) == partner_folded)
					{
						--batch_end;
					}
				}
			}
		}

		UnshelveFilesRequest request;
		request.ShelfChange = options.ShelfChange;
		request.TargetChange = options.TargetChange;
		request.bForce = options.bForce;

		for (size_t index = cursor; index < batch_end; ++index)
		{
			request.Files.PushBack(all_entries[index]);
		}

		cursor = batch_end;

		CR_TRY_ASSIGN(UnshelveFilesResponse response, connection.Request<UnshelveFilesResponse>(request));

		if (response.Files.Size() != request.Files.Size())
		{
			return RemoteError(CR_MAKE_ERROR("UnshelveFiles answered {} of {} files", response.Files.Size(), request.Files.Size()));
		}

		struct CaseRename
		{
			String From;
			String To;
		};

		HaveListBatch batch;
		Array<DownloadFile> downloads;
		Array<String> removals;
		Array<CaseRename> case_renames;
		HashMap<String, ChangeId> response_base_by_folded;

		for (const UnshelveFileResult& file : response.Files)
		{
			if (file.Outcome != EUnshelveOutcome::Refused)
			{
				response_base_by_folded.Insert(FoldPathCase(file.Opened.StreamPath.View()), file.Opened.BaseChange);
			}
		}

		for (const UnshelveFileResult& file : response.Files)
		{
			if (file.Outcome == EUnshelveOutcome::Refused)
			{
				continue;
			}

			batch.OpenedUpserts.PushBack(ToOpenedRow(file.Opened));

			if (file.Outcome == EUnshelveOutcome::ScheduleShelfResolve)
			{
				if (!IsRemovingAction(file.Opened.Action))
				{
					PendingShelfResolve pending;
					pending.ShelfChange = options.ShelfChange;
					pending.BaseChange = file.Opened.BaseChange;

					if (file.Opened.Action == EFileAction::MoveAdd && !file.Opened.MoveSource.IsEmpty())
					{
						const String src_folded = FoldPathCase(file.Opened.MoveSource.View());

						if (src_folded != FoldPathCase(file.Opened.StreamPath.View()))
						{
							if (auto found = response_base_by_folded.Find(src_folded); found != response_base_by_folded.end())
							{
								pending.BaseChange = found->Value;
							}
						}
					}

					pending.TargetBase = file.TargetBase;
					pending.ContentId = file.ContentId;
					pending.Size = file.Size;
					pending.Type = file.Opened.Type;
					batch.TextSets.PushBack(StateText{MakeShelfResolveTextKey(file.Opened.StreamPath.View()), FormatPendingShelfResolve(pending)});
				}

				continue;
			}

			batch.TextClears.PushBack(MakeShelfResolveTextKey(file.Opened.StreamPath.View()));

			if (IsRemovingAction(file.Opened.Action))
			{
				removals.PushBack(file.Opened.StreamPath);
				continue;
			}

			if (file.Opened.Action == EFileAction::MoveAdd &&
			    !file.Opened.MoveSource.IsEmpty() &&
			    FoldPathCase(file.Opened.MoveSource.View()) == FoldPathCase(file.Opened.StreamPath.View()) &&
			    file.Opened.MoveSource != file.Opened.StreamPath)
			{
				case_renames.PushBack(CaseRename{file.Opened.MoveSource, file.Opened.StreamPath});
			}

			DownloadFile& download = downloads.EmplaceBack();
			download.StreamPath = file.Opened.StreamPath;
			download.ContentId = file.ContentId;
			download.Size = file.Size;
			download.Type = file.Opened.Type;
			download.Type.Flags = download.Type.Flags | EFileTypeFlags::Writable;
		}

		ClientResult<> placed = [&]() -> ClientResult<> {
			for (const String& path : removals)
			{
				CR_TRY(RemoveWorkspaceFile(workspace, path.View()));
			}

			for (const CaseRename& rename : case_renames)
			{
				(void)MoveWorkspaceFile(workspace, rename.From.View(), rename.To.View());
			}

			if (!downloads.IsEmpty())
			{
				if (cache == nullptr)
				{
					CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize));
					cache = &own_cache;
				}

				CR_TRY_ASSIGN(
					const DownloadStats dl,
					DownloadFiles(
						workspace,
						connection,
						cache,
						Span<const DownloadFile>(downloads.Data(), downloads.Size()),
						[](size_t, const PlacedFile&) -> Result<> {
							return {};
						},
						options.Transfer));
				result.Download.FilesPlaced += dl.FilesPlaced;
				result.Download.ChunksFromCache += dl.ChunksFromCache;
				result.Download.ChunksFetched += dl.ChunksFetched;
				result.Download.RawBytes += dl.RawBytes;
				result.Download.WireBytes += dl.WireBytes;
				result.Download.Requests += dl.Requests;
				result.Download.Connections = std::max(result.Download.Connections, dl.Connections);
			}

			return {};
		}();

		if (!placed)
		{
			if (!batch.OpenedUpserts.IsEmpty() || !batch.TextSets.IsEmpty() || !batch.TextClears.IsEmpty())
			{
				(void)workspace.GetHaveList().Apply(batch);
			}

			return std::unexpected(std::move(placed.error()));
		}

		if (!batch.OpenedUpserts.IsEmpty() || !batch.TextSets.IsEmpty() || !batch.TextClears.IsEmpty())
		{
			CR_TRY(workspace.GetHaveList().Apply(batch));
		}

		for (UnshelveFileResult& file : response.Files)
		{
			result.Files.PushBack(std::move(file));
		}
	}

	return result;
}

ClientResult<SubmitShelfClientResult> SubmitShelf(Connection& connection, const SubmitShelfOptions& options)
{
	if (options.Change == kDefaultPendingChange)
	{
		return RemoteError(Error(String("Submitting a shelf needs a numbered pending change such as p31")));
	}

	SubmitShelfRequest request;
	request.SubmitKey = options.SubmitKey == UUID::Invalid() ? UUID() : options.SubmitKey;
	request.Change = options.Change;
	request.Description = options.Description;

	ClientResult<SubmitShelfResponse> response = connection.Request<SubmitShelfResponse>(request);

	if (!response)
	{
		if (response.error().IsFromServer())
		{
			return ExplainSubmitRefusal(response.error());
		}

		return std::unexpected(std::move(response.error()));
	}

	SubmitShelfClientResult result;
	result.Change = response->Change;
	result.ShelfChange = options.Change;
	result.Time = response->Time;
	result.bAlreadyCommitted = response->bAlreadyCommitted;

	CR_TRY_ASSIGN(const ChangeDescription described, DescribeChange(connection, result.Change));
	result.Files.Reserve(described.Files.Size());

	for (const FileRecord& record : described.Files)
	{
		SubmittedFile& file = result.Files.EmplaceBack();
		file.StreamPath = record.StreamPath;
		file.Action = record.Action;
		file.Type = record.Type;
		file.ContentId = record.ContentId;
		file.Size = record.Size;
	}

	return result;
}

} // namespace CR

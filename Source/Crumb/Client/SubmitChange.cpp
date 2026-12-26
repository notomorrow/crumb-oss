// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/SubmitChange.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/ResolveMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kMaxNamedRefusedFiles = 10;
constexpr uint64 kLargeChunkFileBytes = 4 * kMiB;

String GetSubmitKeyPath(const Workspace& workspace)
{
	return JoinPath(workspace.GetStateFolder().View(), kSubmitKeyFileName);
}

String FormatKeptSubmit(const UUID& key, PendingChangeId change)
{
	return Format("{} {}", key.ToString(), FormatPendingChangeId(change));
}

Result<> SaveSubmitKey(Workspace& workspace, const UUID& key, PendingChangeId change)
{
	return workspace.GetHaveList().SetText(kSubmitKeyTextKey, FormatKeptSubmit(key, change).View());
}

void ClearSubmitKey(Workspace& workspace)
{
	(void)workspace.GetHaveList().ClearText(kSubmitKeyTextKey);
	(void)RemoveFile(GetSubmitKeyPath(workspace).View());
}

ClientResult<> ReachStage(const SubmitOptions& options, ESubmitStage stage, const SubmitChangeResult& progress)
{
	if (!options.OnStage)
	{
		return {};
	}

	return options.OnStage(stage, progress);
}

String NameRefusedFiles(const RemoteError& error)
{
	const Array<String>& paths = error.Paths();

	if (paths.IsEmpty())
	{
		return String("(the server named no files)");
	}

	String names;

	for (size_t index = 0; index < std::min(paths.Size(), kMaxNamedRefusedFiles); ++index)
	{
		if (index > 0)
		{
			names.Append(", ");
		}

		names.Append(paths[index].View());
	}

	if (paths.Size() > kMaxNamedRefusedFiles)
	{
		names.Append(Format(" and {} more", paths.Size() - kMaxNamedRefusedFiles).View());
	}

	return names;
}

ClientResult<BeginSubmitResult> BeginSubmit(Connection& connection, const SubmitPlan& plan)
{
	const uint64 request_id = connection.NextRequestId();
	Result<> sent = SendBeginSubmit(connection.GetStream(), request_id, plan);

	if (!sent)
	{
		connection.Close();

		return RemoteError(std::move(sent.error()));
	}

	return connection.Fail(ReceiveBeginSubmitResponse(connection.GetStream(), request_id));
}

bool HasOwnBase(const OpenedRow& row)
{
	switch (row.Action)
	{
	case EFileAction::Edit:
	case EFileAction::Delete:
	case EFileAction::MoveDelete:
		return true;
	case EFileAction::MoveAdd:
		return !row.MoveSource.IsEmpty() && FoldPathCase(row.MoveSource.View()) == row.FoldedPath;
	default:
		return false;
	}
}

void ScheduleKnownResolves(
	Workspace& workspace,
	Connection& connection,
	Span<const OpenedRow> rows,
	Span<const Optional<HaveRow>> have_rows)
{
	ScheduleResolveRequest request;

	for (size_t index = 0; index < rows.Size(); ++index)
	{
		const OpenedRow& row = rows[index];

		if (!HasOwnBase(row))
		{
			continue;
		}

		const Optional<HaveRow>& have = have_rows[index];

		if (have.HasValue() && have->Change > row.BaseChange)
		{
			request.Files.PushBack(ScheduleResolveEntry{row.Path, have->Change});
		}
	}

	for (size_t start = 0; start < request.Files.Size(); start += kMaxOpenedRecordsPerFrame)
	{
		ScheduleResolveRequest part;

		for (size_t index = start; index < std::min(request.Files.Size(), start + kMaxOpenedRecordsPerFrame); ++index)
		{
			part.Files.PushBack(request.Files[index]);
		}

		ClientResult<ScheduleResolveResponse> answered = connection.Request<ScheduleResolveResponse>(part);

		if (!answered)
		{
			return;
		}

		Array<OpenedRow> upserts;

		for (const OpenedRecord& record : answered->Files)
		{
			upserts.PushBack(ToOpenedRow(record));
		}

		(void)workspace.GetHaveList().UpdateOpened(Span<const OpenedRow>(upserts.Data(), upserts.Size()), Span<const String>());
	}
}

ClientResult<String> FindPendingDescription(Connection& connection, PendingChangeId change)
{
	CR_TRY_ASSIGN(const Array<PendingChangeRecord> changes, ListPendingChanges(connection));

	for (const PendingChangeRecord& record : changes)
	{
		if (record.Change == change)
		{
			return record.Description;
		}
	}

	return RemoteError(EErrorCode::NotFound, Format("Pending change {} doesn't exist in this workspace", change));
}

Array<String> RevertUnchanged(Workspace& workspace, Connection& connection, PendingChangeId change, Span<const OpenedRow> rows)
{
	Array<String> reverted;

	for (size_t start = 0; start < rows.Size(); start += kMaxPatternsPerRequest)
	{
		RevertFilesRequest request;
		request.bOnlyChange = true;
		request.Change = change;

		for (size_t index = start; index < std::min(rows.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(rows[index].Path);
		}

		Array<String> closed;
		ClientResult<size_t> answered = connection.RequestStream<RevertFilesResponse>(request, [&](RevertFilesResponse&& frame) -> Result<> {
			for (const OpenedRecord& record : frame.Reverted)
			{
				closed.PushBack(record.StreamPath);
			}

			return {};
		});

		if (!answered)
		{
			break;
		}

		for (const String& path : closed)
		{
			Result<Optional<HaveRow>> have = workspace.GetHaveList().Find(path.View());

			if (have && have->HasValue())
			{
				(void)MakeReadOnly(workspace, path.View(), (*have)->Type);
			}

			reverted.PushBack(path);
		}

		(void)workspace.GetHaveList().UpdateOpened(Span<const OpenedRow>(), Span<const String>(closed.Data(), closed.Size()));
	}

	return reverted;
}

} // namespace

Result<Optional<KeptSubmit>> LoadKeptSubmit(Workspace& workspace)
{
	CR_TRY_ASSIGN(const Optional<String> stored, workspace.GetHaveList().GetText(kSubmitKeyTextKey));

	if (stored.HasValue())
	{
		const StringView text = stored->View().Trimmed();
		const size_t space = text.Find(' ');
		const StringView key_text = space == kInvalidIndex ? text : text.Substring(0, space);
		const Optional<UUID> key = UUID::TryParse(key_text);

		if (!key.HasValue() || *key == UUID::Invalid())
		{
			return CR_MAKE_ERROR("State.db keeps '{}' as the submit key, which is not one", text);
		}

		KeptSubmit kept;
		kept.Key = *key;

		if (space != kInvalidIndex)
		{
			CR_TRY_ASSIGN(kept.Change, ParsePendingChangeId(text.Substring(space + 1)));
		}

		return Optional<KeptSubmit>(kept);
	}

	const String path = GetSubmitKeyPath(workspace);

	if (!FileExists(path.View()))
	{
		return Optional<KeptSubmit>();
	}

	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(path.View()));
	const StringView text = StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()).Trimmed();
	const Optional<UUID> key = UUID::TryParse(text);

	if (!key.HasValue() || *key == UUID::Invalid())
	{
		return CR_MAKE_ERROR("{} doesn't hold a submit key", path);
	}

	KeptSubmit kept;
	kept.Key = *key;

	return Optional<KeptSubmit>(kept);
}

Result<Optional<UUID>> LoadSubmitKey(Workspace& workspace)
{
	CR_TRY_ASSIGN(const Optional<KeptSubmit> kept, LoadKeptSubmit(workspace));

	if (!kept.HasValue())
	{
		return Optional<UUID>();
	}

	return Optional<UUID>(kept->Key);
}

ESubmitFilePlan PlanSubmitFile(const SubmitCandidate& candidate, bool keep_unchanged)
{
	const OpenedRow& opened = candidate.Opened;

	if (keep_unchanged || opened.Action != EFileAction::Edit || !candidate.Have.HasValue() || !candidate.LocalId.HasValue())
	{
		return ESubmitFilePlan::Send;
	}

	const HaveRow& have = *candidate.Have;

	if (have.Change == opened.BaseChange && have.ContentId == *candidate.LocalId && have.Type == opened.Type)
	{
		return ESubmitFilePlan::DropUnchanged;
	}

	return ESubmitFilePlan::Send;
}

SubmitFileRecord MakeSubmitFileRecord(const OpenedRow& opened)
{
	SubmitFileRecord record;
	record.StreamPath = opened.Path;
	record.Action = opened.Action;
	record.BaseChange = opened.BaseChange;
	record.Type = opened.Type;

	if (opened.Action == EFileAction::MoveAdd)
	{
		record.MoveSource = opened.MoveSource;
	}

	return record;
}

RemoteError ExplainSubmitRefusal(const RemoteError& error)
{
	const String names = NameRefusedFiles(error);
	String text;

	switch (error.Code())
	{
	case EErrorCode::OutOfDate:
		text = Format("Out of date: someone submitted newer revisions of {}. Nothing was submitted; run crumb sync, then crumb resolve, and submit again. ({})", names, error.Message());
		break;
	case EErrorCode::NeedsResolve:
		text = Format("Needs resolve: {} must be resolved first. Nothing was submitted; run crumb resolve and submit again. ({})", names, error.Message());
		break;
	case EErrorCode::AlreadyExists:
		text = Format("Already exists: {} now exists at head, added by someone else. Nothing was submitted; revert the add, sync, and check the file out to change it. ({})", names, error.Message());
		break;
	case EErrorCode::LockedByOther:
		text = Format("Locked by another workspace: {}. Nothing was submitted. ({})", names, error.Message());
		break;
	default:
		text = Format("The server refused the submit: {}", error.Message());
		break;
	}

	return RemoteError(error.Code(), std::move(text)).WithPaths(error.Paths());
}

namespace {

ClientResult<Array<SubmittedFile>> DescribeSubmittedFiles(Connection& connection, ChangeId change)
{
	CR_TRY_ASSIGN(const ChangeDescription description, DescribeChange(connection, change));
	Array<SubmittedFile> files;
	files.Reserve(description.Files.Size());

	for (const FileRecord& record : description.Files)
	{
		SubmittedFile& file = files.EmplaceBack();
		file.StreamPath = record.StreamPath;
		file.Action = record.Action;
		file.Type = record.Type;
		file.ContentId = record.ContentId;
		file.Size = record.Size;
	}

	return files;
}

ClientResult<> FinishLocalSubmit(Workspace& workspace, const SubmitChangeResult& result)
{
	HaveListBatch batch;

	for (const SubmittedFile& file : result.Files)
	{
		batch.OpenedRemoves.PushBack(file.StreamPath);

		if (IsRemovingAction(file.Action))
		{
			batch.Removes.PushBack(file.StreamPath);
			continue;
		}

		CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(file.StreamPath.View()));

		if (result.bAlreadyCommitted && !FileExists(local.View()))
		{
			continue;
		}

		CR_TRY(SetFileExecutable(local.View(), file.Type.HasFlag(EFileTypeFlags::Executable)));
		CR_TRY(MakeReadOnly(workspace, file.StreamPath.View(), file.Type));

		HaveRow& row = batch.Upserts.EmplaceBack();
		row.Path = file.StreamPath;
		row.Change = result.Change;
		row.ContentId = file.ContentId;
		row.Type = file.Type;
		row.StoredSize = file.Size;
		row.bOffBase = true;
		CR_TRY_ASSIGN(row.Size, GetFileSize(local.View()));
		CR_TRY_ASSIGN(row.WriteTime, GetWriteTime(local.View()));
	}

	batch.TextClears.PushBack(String(kSubmitKeyTextKey));
	CR_TRY(workspace.GetHaveList().Apply(batch));
	ClearSubmitKey(workspace);

	return {};
}

} // namespace

ClientResult<SubmitChangeResult> SubmitChange(Workspace& workspace, Connection& connection, const SubmitOptions& options)
{
	const PendingChangeId change = options.Change;

	if (change == kDefaultPendingChange && options.Description.View().Trimmed().IsEmpty())
	{
		return RemoteError(Error(String("A submit needs a description: -Description \"...\"")));
	}

	CR_TRY_ASSIGN(const Optional<KeptSubmit> kept, LoadKeptSubmit(workspace));

	if (kept.HasValue() && kept->Change != change)
	{
		return RemoteError(Error(Format(
			"An earlier submit of the {} pending change didn't finish; run crumb submit -Change {} to finish it first",
			FormatPendingChangeId(kept->Change),
			FormatPendingChangeId(kept->Change))));
	}

	CR_TRY_ASSIGN(const Array<OpenedRow> opened_rows, workspace.GetHaveList().GetOpened());
	Array<OpenedRow> opened;

	for (const OpenedRow& row : opened_rows)
	{
		if (row.PendingChange == change)
		{
			opened.PushBack(row);
		}
	}

	if (opened.IsEmpty())
	{
		if (kept.HasValue())
		{
			CommitSubmitRequest commit;
			commit.SubmitKey = kept->Key;
			commit.Change = change;
			ClientResult<CommitSubmitResponse> committed = connection.Request<CommitSubmitResponse>(commit);

			if (committed.has_value())
			{
				SubmitChangeResult recovered;
				recovered.PendingChange = change;
				recovered.SubmitKey = kept->Key;
				recovered.Change = committed->Change;
				recovered.bResumed = true;
				recovered.bAlreadyCommitted = true;
				CR_TRY_ASSIGN(recovered.Files, DescribeSubmittedFiles(connection, recovered.Change));
				CR_TRY(FinishLocalSubmit(workspace, recovered));

				return recovered;
			}

			if (!committed.error().IsFromServer())
			{
				return std::unexpected(std::move(committed.error()));
			}

			ClearSubmitKey(workspace);
		}

		return RemoteError(Error(Format("No files are opened in the {} pending change, so there is nothing to submit", FormatPendingChangeId(change))));
	}

	SubmitChangeResult result;
	result.PendingChange = change;
	SubmitPlan plan;
	plan.Change = change;
	plan.Description = options.Description;
	Array<UploadSource> sources;
	Array<OpenedRow> unchanged;

	struct PreparedSubmitFile
	{
		String LocalPath;
		Optional<HaveRow> Have;
		ChunkedContent Chunked;
		Optional<Error> ChunkError;
		bool bHasContent = false;
	};

	Array<PreparedSubmitFile> prepared;
	prepared.Resize(opened.Size());
	Array<uint32> small_indices;
	Array<uint32> large_indices;

	for (uint32 index = 0; index < opened.Size(); ++index)
	{
		const OpenedRow& row = opened[index];
		CR_TRY_ASSIGN(prepared[index].Have, workspace.GetHaveList().Find(row.Path.View()));

		if (!IsRemovingAction(row.Action))
		{
			CR_TRY_ASSIGN(prepared[index].LocalPath, workspace.ToLocalPath(row.Path.View()));

			if (!FileExists(prepared[index].LocalPath.View()))
			{
				return RemoteError(CR_MAKE_ERROR("{} is opened for {} but is missing from disk", row.Path, row.Action));
			}

			prepared[index].bHasContent = true;
			const Result<uint64> file_size = GetFileSize(prepared[index].LocalPath.View());

			if (file_size && *file_size >= kLargeChunkFileBytes)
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
			ChunkStoredForm(prepared[index].LocalPath.View(), opened[index].Type, chunker_settings, inner_tasks);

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

	Array<Optional<HaveRow>> have_rows;
	have_rows.Reserve(opened.Size());

	for (size_t index = 0; index < opened.Size(); ++index)
	{
		const OpenedRow& row = opened[index];
		PreparedSubmitFile& item = prepared[index];
		have_rows.PushBack(item.Have);

		if (item.ChunkError.HasValue())
		{
			return RemoteError(CR_MAKE_ERROR("{} can't be read: {}", row.Path, item.ChunkError->Message()));
		}

		SubmitCandidate candidate;
		candidate.Opened = row;
		candidate.Have = item.Have;
		SubmitFile file;
		file.Record = MakeSubmitFileRecord(row);

		if (item.bHasContent)
		{
			file.Record.ContentId = item.Chunked.Id;
			file.Record.Size = item.Chunked.Size;
			file.Chunks = std::move(item.Chunked.Chunks);
			candidate.LocalId = file.Record.ContentId;
		}

		if (PlanSubmitFile(candidate, options.bKeepUnchanged) == ESubmitFilePlan::DropUnchanged)
		{
			unchanged.PushBack(row);
			continue;
		}

		SubmittedFile& submitted = result.Files.EmplaceBack();
		submitted.StreamPath = row.Path;
		submitted.Action = row.Action;
		submitted.Type = row.Type;
		submitted.ContentId = file.Record.ContentId;
		submitted.Size = file.Record.Size;

		if (item.bHasContent)
		{
			UploadSource& source = sources.EmplaceBack();
			source.LocalPath = std::move(item.LocalPath);
			source.Type = row.Type;
			source.Chunks = file.Chunks;
		}

		plan.Files.PushBack(std::move(file));
	}

	if (plan.Files.IsEmpty())
	{
		if (kept.HasValue())
		{
			ClearSubmitKey(workspace);
		}

		result.Unchanged = RevertUnchanged(workspace, connection, change, Span<const OpenedRow>(unchanged.Data(), unchanged.Size()));

		return RemoteError(Error(Format(
			"No opened file differs from its base, so nothing was submitted; {} unchanged file(s) were reverted. Use -KeepUnchanged to submit them anyway",
			result.Unchanged.Size())));
	}

	ScheduleKnownResolves(
		workspace,
		connection,
		Span<const OpenedRow>(opened.Data(), opened.Size()),
		Span<const Optional<HaveRow>>(have_rows.Data(), have_rows.Size()));

	if (plan.Description.View().Trimmed().IsEmpty())
	{
		CR_TRY_ASSIGN(plan.Description, FindPendingDescription(connection, change));

		if (plan.Description.View().Trimmed().IsEmpty())
		{
			return RemoteError(Error(Format("Pending change {} has no description; give one with -Description \"...\"", change)));
		}
	}

	if (kept.HasValue())
	{
		plan.SubmitKey = kept->Key;
		result.bResumed = true;
	}
	else
	{
		plan.SubmitKey = UUID();
		CR_TRY(SaveSubmitKey(workspace, plan.SubmitKey, change));
	}

	result.SubmitKey = plan.SubmitKey;
	CR_TRY(ReachStage(options, ESubmitStage::Chunked, result));

	for (uint32 attempt = 0;; ++attempt)
	{
		ClientResult<BeginSubmitResult> begun = BeginSubmit(connection, plan);

		if (!begun)
		{
			if (begun.error().IsFromServer())
			{
				ClearSubmitKey(workspace);

				return ExplainSubmitRefusal(begun.error());
			}

			return std::unexpected(std::move(begun.error()));
		}

		if (begun->Submitted != ChangeId(0))
		{
			result.Change = begun->Submitted;
			result.bAlreadyCommitted = true;
			break;
		}

		result.MissingChunks += begun->Missing.Size();
		CR_TRY(ReachStage(options, ESubmitStage::Begun, result));

		CR_TRY_ASSIGN(
			const UploadStats uploaded,
			UploadChunks(
				connection,
				Span<const UploadSource>(sources.Data(), sources.Size()),
				Span<const ContentHash>(begun->Missing.Data(), begun->Missing.Size()),
				options.Transfer));
		result.Upload.ChunksSent += uploaded.ChunksSent;
		result.Upload.ChunksStored += uploaded.ChunksStored;
		result.Upload.RawBytes += uploaded.RawBytes;
		result.Upload.WireBytes += uploaded.WireBytes;
		result.Upload.Requests += uploaded.Requests;
		result.Upload.Connections = std::max(result.Upload.Connections, uploaded.Connections);
		CR_TRY(ReachStage(options, ESubmitStage::Uploaded, result));

		CommitSubmitRequest commit;
		commit.SubmitKey = plan.SubmitKey;
		commit.Change = plan.Change;
		ClientResult<CommitSubmitResponse> committed = connection.Request<CommitSubmitResponse>(commit);

		if (!committed)
		{
			if (committed.error().Code() == EErrorCode::MissingChunks && attempt == 0)
			{
				continue;
			}

			if (committed.error().IsFromServer())
			{
				ClearSubmitKey(workspace);

				return ExplainSubmitRefusal(committed.error());
			}

			return std::unexpected(std::move(committed.error()));
		}

		result.Change = committed->Change;
		result.bAlreadyCommitted = committed->bAlreadyCommitted;
		break;
	}

	if (result.bAlreadyCommitted)
	{
		CR_TRY_ASSIGN(result.Files, DescribeSubmittedFiles(connection, result.Change));
	}

	CR_TRY(ReachStage(options, ESubmitStage::Committed, result));
	CR_TRY(FinishLocalSubmit(workspace, result));

	if (!unchanged.IsEmpty())
	{
		result.Unchanged = RevertUnchanged(workspace, connection, change, Span<const OpenedRow>(unchanged.Data(), unchanged.Size()));
	}

	return result;
}

} // namespace CR

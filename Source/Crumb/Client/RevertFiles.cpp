// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/RevertFiles.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

ClientResult<Array<OpenedRecord>> ListOpenedFor(Connection& connection, Span<const String> patterns, Optional<PendingChangeId> change)
{
	Array<OpenedRecord> records;

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		ListOpenedRequest request;
		request.bOnlyChange = change.HasValue();
		request.Change = change.HasValue() ? *change : kDefaultPendingChange;

		for (size_t index = start; index < std::min(patterns.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		CR_TRY(connection.RequestStream<ListOpenedResponse>(request, [&](ListOpenedResponse&& frame) -> Result<> {
			for (OpenedRecord& record : frame.Files)
			{
				records.PushBack(std::move(record));
			}

			return {};
		}));
	}

	return records;
}

Result<bool> IsSameAsHave(Workspace& workspace, const HaveRow& have)
{
	CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(have.Path.View()));

	if (!FileExists(local.View()))
	{
		return false;
	}

	Result<StoredFormHash> hash = HashStoredForm(local.View(), have.Type);

	return hash.has_value() && hash->Id == have.ContentId;
}

class FileRestorer
{
public:
	FileRestorer(Workspace& workspace, Connection& connection, const RevertOptions& options, RevertFilesResult& out_result)
		: mWorkspace(workspace), mConnection(connection), mOptions(options), mResult(out_result)
	{
	}

	ClientResult<> Restore(Span<const OpenedRecord> records)
	{
		HaveListBatch batch;
		Array<HaveRow> fetches;
		Array<size_t> fetch_files;
		CR_TRY_ASSIGN(const ChangeId base_change, mWorkspace.GetHaveList().GetBaseChange());

		for (const OpenedRecord& record : records)
		{
			batch.OpenedRemoves.PushBack(record.StreamPath);
			batch.TextClears.PushBack(MakeShelfResolveTextKey(record.StreamPath.View()));
		}

		ClientResult<> restored = [&]() -> ClientResult<> {
			Array<HaveRow> check_deleted;

			for (const OpenedRecord& record : records)
			{
				if (record.Action == EFileAction::Add || record.HeadChange != ChangeId(0))
				{
					continue;
				}

				StringView restore_path = record.StreamPath.View();

				if (record.Action == EFileAction::MoveAdd)
				{
					const bool case_only = !record.MoveSource.IsEmpty() &&
					                       FoldPathCase(record.MoveSource.View()) == FoldPathCase(record.StreamPath.View());

					if (!case_only)
					{
						continue;
					}

					restore_path = record.MoveSource.View();
				}

				CR_TRY_ASSIGN(Optional<HaveRow> have, mWorkspace.GetHaveList().Find(restore_path));

				if (have.HasValue() && base_change > have->Change)
				{
					check_deleted.PushBack(std::move(*have));
				}
			}

			Array<String> deleted_at_base;

			if (!check_deleted.IsEmpty())
			{
				CR_TRY_ASSIGN(deleted_at_base, FindDeletedAt(Span<const HaveRow>(check_deleted.Data(), check_deleted.Size()), base_change));
			}

			auto is_deleted_at_base = [&](StringView path) {
				const String folded = FoldPathCase(path);

				for (const String& gone : deleted_at_base)
				{
					if (gone == folded)
					{
						return true;
					}
				}

				return false;
			};

			for (const OpenedRecord& record : records)
			{
				const size_t file_index = mResult.Reverted.Size();
				mResult.Reverted.PushBack(RevertedFile{record.StreamPath, record.Action, false});

				if (mOptions.bKeepLocal)
				{
					continue;
				}

				StringView restore_path = record.StreamPath.View();

				if (record.Action == EFileAction::Add)
				{
					if (mOptions.bDeleteAdded)
					{
						CR_TRY(RemoveWorkspaceFile(mWorkspace, record.StreamPath.View()));
					}

					continue;
				}

				if (record.Action == EFileAction::MoveAdd)
				{
					const bool case_only = !record.MoveSource.IsEmpty() &&
					                       FoldPathCase(record.MoveSource.View()) == FoldPathCase(record.StreamPath.View());

					if (!case_only)
					{
						CR_TRY(RemoveWorkspaceFile(mWorkspace, record.StreamPath.View()));
						continue;
					}

					if (record.MoveSource != record.StreamPath)
					{
						CR_TRY(MoveWorkspaceFile(mWorkspace, record.StreamPath.View(), record.MoveSource.View()));
					}

					restore_path = record.MoveSource.View();
				}

				CR_TRY_ASSIGN(Optional<HaveRow> have, mWorkspace.GetHaveList().Find(restore_path));

				if (!have.HasValue())
				{
					continue;
				}

				if (is_deleted_at_base(have->Path.View()))
				{
					CR_TRY(RemoveWorkspaceFile(mWorkspace, have->Path.View()));
					batch.Removes.PushBack(have->Path);
					continue;
				}

				if (base_change != ChangeId(0) && have->Change < base_change)
				{
					have->bOffBase = true;
				}

				CR_TRY_ASSIGN(const bool same, IsSameAsHave(mWorkspace, *have));

				if (!same)
				{
					fetches.PushBack(std::move(*have));
					fetch_files.PushBack(file_index);
					continue;
				}

				CR_TRY(MakeReadOnly(mWorkspace, have->Path.View(), have->Type));
				CR_TRY_ASSIGN(const String local, mWorkspace.ToLocalPath(have->Path.View()));
				CR_TRY_ASSIGN(have->Size, GetFileSize(local.View()));
				CR_TRY_ASSIGN(have->WriteTime, GetWriteTime(local.View()));
				batch.Upserts.PushBack(std::move(*have));
			}

			if (!fetches.IsEmpty())
			{
				CR_TRY(Fetch(Span<const HaveRow>(fetches.Data(), fetches.Size()), batch));

				for (const size_t file_index : fetch_files)
				{
					mResult.Reverted[file_index].bFetched = true;
				}
			}

			return {};
		}();

		if (!restored)
		{
			(void)mWorkspace.GetHaveList().Apply(batch);

			return restored;
		}

		CR_TRY(mWorkspace.GetHaveList().Apply(batch));

		return {};
	}

private:
	ClientResult<Array<String>> FindDeletedAt(Span<const HaveRow> haves, ChangeId change)
	{
		Array<String> deleted;

		for (size_t start = 0; start < haves.Size(); start += kMaxRevisionQueriesPerRequest)
		{
			const size_t end = std::min(haves.Size(), start + kMaxRevisionQueriesPerRequest);
			ResolveRevisionsRequest request;
			request.Stream = mWorkspace.GetConfig().Stream;

			for (size_t index = start; index < end; ++index)
			{
				RevisionQuery& query = request.Queries.EmplaceBack();
				query.StreamPath = haves[index].Path;
				query.AtChange = change;
			}

			CR_TRY_ASSIGN(const ResolveRevisionsResponse response, mConnection.Request<ResolveRevisionsResponse>(request));

			if (response.Files.Size() != request.Queries.Size())
			{
				return RemoteError(CR_MAKE_ERROR("The server answered {} revisions of the {} asked", response.Files.Size(), request.Queries.Size()));
			}

			for (size_t index = start; index < end; ++index)
			{
				const FileRecord& revision = response.Files[index - start];

				if (revision.Change == ChangeId(0) || IsRemovingAction(revision.Action))
				{
					deleted.PushBack(FoldPathCase(haves[index].Path.View()));
				}
			}
		}

		return deleted;
	}
	ClientResult<> Fetch(Span<const HaveRow> haves, HaveListBatch& batch)
	{
		Array<DownloadFile> downloads;
		downloads.Reserve(haves.Size());

		for (size_t start = 0; start < haves.Size(); start += kMaxRevisionQueriesPerRequest)
		{
			const size_t end = std::min(haves.Size(), start + kMaxRevisionQueriesPerRequest);
			ResolveRevisionsRequest request;
			request.Stream = mWorkspace.GetConfig().Stream;

			for (size_t index = start; index < end; ++index)
			{
				RevisionQuery& query = request.Queries.EmplaceBack();
				query.StreamPath = haves[index].Path;
				query.AtChange = haves[index].Change;
			}

			CR_TRY_ASSIGN(const ResolveRevisionsResponse response, mConnection.Request<ResolveRevisionsResponse>(request));

			if (response.Files.Size() != request.Queries.Size())
			{
				return RemoteError(CR_MAKE_ERROR("The server answered {} revisions of the {} asked", response.Files.Size(), request.Queries.Size()));
			}

			for (size_t index = start; index < end; ++index)
			{
				const FileRecord& revision = response.Files[index - start];

				if (revision.ContentId != haves[index].ContentId)
				{
					return RemoteError(CR_MAKE_ERROR("The server's revision of {} at {} is not the one the workspace has", haves[index].Path, haves[index].Change));
				}

				DownloadFile& download = downloads.EmplaceBack();
				download.StreamPath = haves[index].Path;
				download.ContentId = haves[index].ContentId;
				download.Size = revision.Size;
				download.Type = haves[index].Type;
			}
		}

		ChunkCache own_cache;
		ChunkCache* cache = mOptions.pCache;

		if (cache == nullptr)
		{
			CR_TRY(own_cache.Open(mWorkspace.GetCacheFolder().View(), mWorkspace.GetConfig().CacheMaxSize));
			cache = &own_cache;
		}

		CR_TRY(DownloadFiles(
			mWorkspace,
			mConnection,
			cache,
			Span<const DownloadFile>(downloads.Data(), downloads.Size()),
			[&](size_t index, const PlacedFile& placed) -> Result<> {
				HaveRow row = haves[index];
				row.Size = placed.Size;
				row.WriteTime = placed.WriteTime;
				batch.Upserts.PushBack(std::move(row));

				return {};
			},
			mOptions.Transfer));

		return {};
	}

	Workspace& mWorkspace;
	Connection& mConnection;
	const RevertOptions& mOptions;
	RevertFilesResult& mResult;
};

} // namespace

ClientResult<Array<String>> ResolvePathPatterns(Workspace& workspace, Span<const String> paths, StringView current_folder)
{
	Array<String> patterns;

	for (const String& path : paths)
	{
		CR_TRY_ASSIGN(String pattern, workspace.ResolveStreamPattern(path.View(), current_folder));

		if (pattern.View() != "..." && !pattern.View().EndsWith("...") && !pattern.View().Contains("*"))
		{
			const String local = pattern.IsEmpty() ? String(workspace.GetRoot()) : JoinPath(workspace.GetRoot(), pattern.View());

			if (pattern.IsEmpty())
			{
				pattern = String("...");
			}
			else if (FolderExists(local.View()) || path.View().EndsWith("/"))
			{
				pattern = Format("{}/...", pattern);
			}
		}

		patterns.PushBack(std::move(pattern));
	}

	return patterns;
}

ClientResult<RevertFilesResult> RevertFiles(Workspace& workspace, Connection& connection, const RevertOptions& options)
{
	Array<String> patterns;

	if (options.Paths.IsEmpty())
	{
		if (!options.Change.HasValue() && !options.bOnlyUnchanged)
		{
			return RemoteError(Error(String("Name the files to revert")));
		}

		patterns.PushBack(String("..."));
	}
	else
	{
		CR_TRY_ASSIGN(patterns, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));
	}

	RevertFilesResult result;

	if (options.bOnlyUnchanged)
	{
		CR_TRY_ASSIGN(const Array<OpenedRecord> opened, ListOpenedFor(connection, Span<const String>(patterns.Data(), patterns.Size()), options.Change));
		patterns.Clear();

		for (const OpenedRecord& record : opened)
		{
			if (record.Action != EFileAction::Edit)
			{
				result.Skipped.PushBack(SkippedFile{record.StreamPath, Format("opened for {}, which -Unchanged leaves opened", record.Action)});
				continue;
			}

			CR_TRY_ASSIGN(const Optional<HaveRow> have, workspace.GetHaveList().Find(record.StreamPath.View()));
			CR_TRY_ASSIGN(const bool same, have.HasValue() ? IsSameAsHave(workspace, *have) : Result<bool>(false));

			if (!same)
			{
				result.Skipped.PushBack(SkippedFile{record.StreamPath, String("differs from its have revision")});
				continue;
			}

			patterns.PushBack(record.StreamPath);
		}
	}

	FileRestorer restorer(workspace, connection, options, result);

	for (size_t start = 0; start < patterns.Size(); start += kMaxPatternsPerRequest)
	{
		RevertFilesRequest request;
		request.bOnlyChange = options.Change.HasValue();
		request.Change = options.Change.HasValue() ? *options.Change : kDefaultPendingChange;

		for (size_t index = start; index < std::min(patterns.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(patterns[index]);
		}

		Array<OpenedRecord> records;
		CR_TRY(connection.RequestStream<RevertFilesResponse>(request, [&](RevertFilesResponse&& frame) -> Result<> {
			for (OpenedRecord& record : frame.Reverted)
			{
				records.PushBack(std::move(record));
			}

			return {};
		}));

		CR_TRY(restorer.Restore(Span<const OpenedRecord>(records.Data(), records.Size())));
	}

	return result;
}

ClientResult<Array<RevertedFile>> RevertFiles(
	Workspace& workspace,
	Connection& connection,
	Span<const String> paths,
	StringView current_folder)
{
	RevertOptions options;
	options.Paths = paths;
	options.CurrentFolder = current_folder;
	options.Transfer.MaxConnections = workspace.GetConfig().TransferConnections;
	CR_TRY_ASSIGN(RevertFilesResult result, RevertFiles(workspace, connection, options));

	return std::move(result.Reverted);
}

} // namespace CR

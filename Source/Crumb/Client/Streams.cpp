// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Streams.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/ManageWorkspaces.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

namespace CR {

ClientResult<CreateStreamClientResult> CreateStream(Connection& connection, const CreateStreamOptions& options)
{
	CreateStreamRequest request;
	request.Root = options.Root;
	request.ParentRoot = options.ParentRoot;
	request.AtChange = options.AtChange;
	request.Description = options.Description;
	CR_TRY_ASSIGN(const CreateStreamResponse response, connection.Request<CreateStreamResponse>(request));

	CreateStreamClientResult result;
	result.Stream = response.Stream;
	result.Change = response.Change;
	result.FileCount = response.FileCount;

	return result;
}

ClientResult<Array<StreamRecord>> ListStreams(
	Connection& connection,
	StringView depot_name,
	bool include_closed)
{
	ListStreamsRequest request;
	request.DepotName = depot_name;
	request.bIncludeClosed = include_closed;
	CR_TRY_ASSIGN(const ListStreamsResponse response, connection.Request<ListStreamsResponse>(request));

	return response.Streams;
}

ClientResult<StreamRecord> CloseStream(Connection& connection, StringView root)
{
	CloseStreamRequest request;
	request.Root = root;
	CR_TRY_ASSIGN(const CloseStreamResponse response, connection.Request<CloseStreamResponse>(request));

	return response.Stream;
}

ClientResult<SyncFilesResult> SwitchStream(
	Workspace& workspace,
	Connection& connection,
	StringView target_stream,
	const TransferOptions& transfer,
	bool allow_mass_delete)
{
	CR_TRY_ASSIGN(const Array<OpenedRow> opened, workspace.GetHaveList().GetOpened());

	if (!opened.IsEmpty())
	{
		return RemoteError(CR_MAKE_ERROR(
			"This workspace has {} opened file(s). Submit, shelve and revert, or revert them before switching streams.",
			opened.Size()));
	}

	UpdateWorkspaceOptions update;
	update.Stream = String(target_stream);
	CR_TRY(UpdateWorkspace(workspace, connection, update));

	HaveListBatch reset_base;
	reset_base.BaseChange = ChangeId(0);
	reset_base.bClearOffBase = true;
	CR_TRY(workspace.GetHaveList().Apply(reset_base));

	SyncOptions sync;
	sync.bAllowMassDelete = allow_mass_delete;
	sync.Transfer = transfer;

	return SyncFiles(workspace, connection, nullptr, sync);
}

ClientResult<StreamMergeResult> MergeStream(
	Workspace& workspace,
	Connection& connection,
	const StreamMergeOptions& options)
{
	if (FoldPathCase(options.SourceStream.View()) == FoldPathCase(workspace.GetConfig().Stream.View()))
	{
		return RemoteError(Error(String("Source stream is the same as the workspace's stream")));
	}

	StreamFilesOptions source_opts;
	source_opts.Stream = options.SourceStream;
	source_opts.Change = options.AtChange;
	CR_TRY_ASSIGN(const StreamFiles source_files, ListStreamFiles(workspace, connection, source_opts));

	StreamFilesOptions target_opts;
	target_opts.Stream = workspace.GetConfig().Stream;
	CR_TRY_ASSIGN(const StreamFiles target_files, ListStreamFiles(workspace, connection, target_opts));

	HashMap<String, FileRecord> target_map;
	target_map.Reserve(target_files.Files.Size());

	for (const FileRecord& file : target_files.Files)
	{
		target_map.Insert(FoldPathCase(file.StreamPath.View()), file);
	}

	StreamMergeResult result;
	result.SourceStream = options.SourceStream;
	result.SourceChange = source_files.Change;
	result.bPreview = options.bPreview;

	struct PlannedMerge
	{
		size_t EntryIndex = 0;
		const FileRecord* pSource = nullptr;
	};

	Array<PlannedMerge> adds;
	Array<PlannedMerge> edits;

	for (const FileRecord& src : source_files.Files)
	{
		if (!workspace.GetConfig().View.Includes(src.StreamPath.View()))
		{
			continue;
		}

		const String folded = FoldPathCase(src.StreamPath.View());
		const auto found_target = target_map.Find(folded);

		if (found_target == target_map.end())
		{
			const size_t entry_index = result.Entries.Size();
			result.Entries.PushBack(StreamMergeEntry{
				src.StreamPath,
				String("add"),
				src.Change,
				ChangeId(0),
				Format("new from {}@{}", options.SourceStream, src.Change),
				false,
				false});
			adds.PushBack(PlannedMerge{entry_index, &src});
			continue;
		}

		const FileRecord& dst = found_target->Value;

		if (src.ContentId == dst.ContentId && src.Type == dst.Type)
		{
			continue;
		}

		const size_t entry_index = result.Entries.Size();
		result.Entries.PushBack(StreamMergeEntry{
			src.StreamPath,
			String("edit"),
			src.Change,
			dst.Change,
			Format("from {}@{} (target @{})", options.SourceStream, src.Change, dst.Change),
			src.Change != dst.Change,
			false});
		edits.PushBack(PlannedMerge{entry_index, &src});
	}

	if (options.bPreview)
	{
		return result;
	}

	Array<DownloadFile> downloads;
	downloads.Reserve(adds.Size() + edits.Size());

	for (const PlannedMerge& add : adds)
	{
		DownloadFile& dl = downloads.EmplaceBack();
		dl.StreamPath = add.pSource->StreamPath;
		dl.ContentId = add.pSource->ContentId;
		dl.Size = add.pSource->Size;
		dl.Type = add.pSource->Type;
		dl.Type.Flags = dl.Type.Flags | EFileTypeFlags::Writable;
	}

	ChunkCache own_cache;
	ChunkCache* cache = nullptr;
	auto ensure_cache = [&]() -> Result<ChunkCache*> {
		if (cache == nullptr)
		{
			CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize));
			cache = &own_cache;
		}

		return cache;
	};

	if (!edits.IsEmpty())
	{
		Array<String> edit_paths;
		edit_paths.Reserve(edits.Size());

		for (const PlannedMerge& edit : edits)
		{
			edit_paths.PushBack(edit.pSource->StreamPath);
		}

		CR_TRY_ASSIGN(ChunkCache* opened_cache, ensure_cache());
		CheckoutOptions co_opts;
		co_opts.Paths = Span<const String>(edit_paths.Data(), edit_paths.Size());
		co_opts.Change = options.TargetChange;
		co_opts.bSyncFirst = true;
		co_opts.pCache = opened_cache;
		co_opts.Transfer = options.Transfer;
		ClientResult<CheckoutResult> checked = CheckoutFiles(workspace, connection, co_opts);

		if (!checked)
		{
			for (const PlannedMerge& edit : edits)
			{
				result.Entries[edit.EntryIndex].Detail = String(checked.error().Message());
			}
		}
		else
		{
			HashMap<String, EErrorCode> refused_folded;

			for (const OpenedRecord& ref : checked->Refused)
			{
				refused_folded.Insert(FoldPathCase(ref.StreamPath.View()), ref.Refusal);
			}

			for (const PlannedMerge& edit : edits)
			{
				const String folded = FoldPathCase(edit.pSource->StreamPath.View());

				if (const auto refused = refused_folded.Find(folded); refused != refused_folded.end())
				{
					result.Entries[edit.EntryIndex].Detail = Format("refused ({})", refused->Value);
					continue;
				}

				DownloadFile& dl = downloads.EmplaceBack();
				dl.StreamPath = edit.pSource->StreamPath;
				dl.ContentId = edit.pSource->ContentId;
				dl.Size = edit.pSource->Size;
				dl.Type = edit.pSource->Type;
				dl.Type.Flags = dl.Type.Flags | EFileTypeFlags::Writable;
				result.Entries[edit.EntryIndex].bOpened = true;
			}
		}
	}

	if (!downloads.IsEmpty())
	{
		CR_TRY_ASSIGN(ChunkCache* opened_cache, ensure_cache());
		CR_TRY(DownloadFiles(
			workspace,
			connection,
			opened_cache,
			Span<const DownloadFile>(downloads.Data(), downloads.Size()),
			[](size_t, const PlacedFile&) -> Result<> {
				return {};
			},
			options.Transfer));
	}

	if (!adds.IsEmpty())
	{
		struct AddTypeGroup
		{
			FileType Type;
			Array<size_t> EntryIndices;
			Array<String> Paths;
		};

		Array<AddTypeGroup> groups;

		for (const PlannedMerge& add : adds)
		{
			size_t found = groups.Size();

			for (size_t g = 0; g < groups.Size(); ++g)
			{
				if (groups[g].Type == add.pSource->Type)
				{
					found = g;
					break;
				}
			}

			if (found == groups.Size())
			{
				AddTypeGroup& group = groups.EmplaceBack();
				group.Type = add.pSource->Type;
			}

			groups[found].EntryIndices.PushBack(add.EntryIndex);
			groups[found].Paths.PushBack(add.pSource->StreamPath);
		}

		for (const AddTypeGroup& group : groups)
		{
			AddFilesOptions add_opts;
			add_opts.Paths = Span<const String>(group.Paths.Data(), group.Paths.Size());
			add_opts.Type = group.Type;
			add_opts.Change = options.TargetChange;
			add_opts.pTasks = options.Transfer.pTasks;
			ClientResult<AddFilesResult> added = AddFiles(workspace, connection, add_opts);

			if (!added)
			{
				for (const size_t entry_index : group.EntryIndices)
				{
					result.Entries[entry_index].bOpened = false;
					result.Entries[entry_index].Detail = added.error().Message();
				}
			}
			else
			{
				HashSet<String> added_folded;

				for (const AddedFile& rec : added->Added)
				{
					added_folded.Insert(FoldPathCase(rec.StreamPath.View()));
				}

				for (const size_t entry_index : group.EntryIndices)
				{
					result.Entries[entry_index].bOpened =
						added_folded.Contains(FoldPathCase(result.Entries[entry_index].StreamPath.View()).View());
				}
			}
		}
	}

	return result;
}

} // namespace CR

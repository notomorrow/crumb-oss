// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Streams.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/ManageWorkspaces.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

namespace CR {

namespace {

Result<> WriteStreamFileToWorkspace(
	const Workspace& workspace,
	Connection& connection,
	const FileRecord& source)
{
	CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(source.StreamPath.View()));
	const StringView folder = FolderOf(local.View());

	if (!folder.IsEmpty())
	{
		CR_TRY(CreateFolders(folder));
	}

	const bool to_crlf = source.Type.Base == EFileTypeBase::Text &&
	                     ResolveLineEndings(workspace.GetConfig().LineEndings) == ELineEndings::CRLF;
	const String temp = workspace.MakeTempPath();
	File file;
	CR_TRY(file.Open(temp.View(), File::EModType::Write, File::EDataType::Binary));
	ClientResult<DownloadStats> read = ReadContent(connection, nullptr, source.ContentId, source.Size, [&](ConstByteView bytes) -> Result<> {
		if (!to_crlf)
		{
			return file.WriteRaw(bytes.Data(), bytes.Size());
		}

		String converted = ConvertLineEndings(
			StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()),
			ELineEndings::CRLF);

		return file.WriteRaw(converted.CStr(), converted.Size());
	});
	Result<> flushed = read ? file.Flush() : Result<>();
	Result<> closed = file.Close();

	if (!read || !flushed || !closed)
	{
		(void)RemoveFile(temp.View());

		if (!read)
		{
			return Error(String(read.error().Message()));
		}

		return !flushed ? flushed : closed;
	}

	CR_TRY(SetFileExecutable(temp.View(), source.Type.HasFlag(EFileTypeFlags::Executable)));

	if (FileExists(local.View()))
	{
		(void)SetFileReadOnly(local.View(), false);
	}

	Result<> renamed = RenameFile(temp.View(), local.View());

	if (!renamed)
	{
		(void)RemoveFile(temp.View());

		return renamed;
	}

	return {};
}

} // namespace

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

	HashMap<String, FileRecord> source_map;
	HashMap<String, FileRecord> target_map;

	for (const FileRecord& file : source_files.Files)
	{
		source_map.Insert(FoldPathCase(file.StreamPath.View()), file);
	}

	for (const FileRecord& file : target_files.Files)
	{
		target_map.Insert(FoldPathCase(file.StreamPath.View()), file);
	}

	StreamMergeResult result;
	result.SourceStream = options.SourceStream;
	result.SourceChange = source_files.Change;
	result.bPreview = options.bPreview;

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
			StreamMergeEntry entry{src.StreamPath, String("add"), src.Change, ChangeId(0), Format("new from {}@{}", options.SourceStream, src.Change), false, false};

			if (!options.bPreview)
			{
				CR_TRY(WriteStreamFileToWorkspace(workspace, connection, src));
				const String paths[] = {src.StreamPath};
				AddFilesOptions add_opts;
				add_opts.Paths = Span<const String>(paths, 1);
				add_opts.Type = src.Type;
				add_opts.Change = options.TargetChange;
				ClientResult<AddFilesResult> added = AddFiles(workspace, connection, add_opts);
				entry.bOpened = added.has_value() && !added->Added.IsEmpty();

				if (!added)
				{
					entry.Detail = added.error().Message();
				}
			}

			result.Entries.PushBack(std::move(entry));
			continue;
		}

		const FileRecord& dst = found_target->Value;

		if (src.ContentId == dst.ContentId && src.Type == dst.Type)
		{
			continue;
		}

		StreamMergeEntry entry{
			src.StreamPath,
			String("edit"),
			src.Change,
			dst.Change,
			Format("from {}@{} (target @{})", options.SourceStream, src.Change, dst.Change),
			src.Change != dst.Change,
			false};

		if (!options.bPreview)
		{
			const String paths[] = {src.StreamPath};
			CheckoutOptions co_opts;
			co_opts.Paths = Span<const String>(paths, 1);
			co_opts.Change = options.TargetChange;
			co_opts.bSyncFirst = true;
			co_opts.Transfer = options.Transfer;
			ClientResult<CheckoutResult> checked = CheckoutFiles(workspace, connection, co_opts);

			if (!checked || !checked->Refused.IsEmpty())
			{
				entry.Detail = !checked ? String(checked.error().Message()) : Format("refused ({})", checked->Refused[0].Refusal);
			}
			else
			{
				CR_TRY(WriteStreamFileToWorkspace(workspace, connection, src));
				entry.bOpened = true;
			}
		}

		result.Entries.PushBack(std::move(entry));
	}

	return result;
}

} // namespace CR

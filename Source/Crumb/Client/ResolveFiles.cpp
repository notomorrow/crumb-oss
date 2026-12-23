// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/ResolveFiles.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/ResolveMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>
#include <Crumb/Common/Text/MergeText.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kNoQuery = ~size_t(0);

struct ResolveItem
{
	OpenedRow Opened;
	Optional<HaveRow> Have;
	Optional<PendingShelfResolve> ShelfResolve;
	String LocalStreamPath;
	bool bOwnBase = false;
	bool bNeedsResolve = false;
	size_t BaseQuery = kNoQuery;
	size_t CheckQuery = kNoQuery;
};

ConstByteView AsBytes(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}

ClientResult<String> ReadContentText(Connection& connection, ChunkCache* cache, const ContentHash& id, uint64 size)
{
	String text;
	text.Reserve(static_cast<size_t>(size));
	CR_TRY(ReadContent(connection, cache, id, size, [&](ConstByteView bytes) -> Result<> {
		text.Append(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

		return {};
	}));

	return text;
}

Result<String> ReadStoredText(StringView local_path, const FileType& type)
{
	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(local_path));
	String text(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

	if (type.Base == EFileTypeBase::Text)
	{
		NormalizeLineEndingsInPlace(text);
	}

	return text;
}

Result<> ReplaceLocalFile(StringView temp_path, StringView local_path, const FileType& type)
{
	Result<> placed = [&]() -> Result<> {
		CR_TRY(SetFileExecutable(temp_path, type.HasFlag(EFileTypeFlags::Executable)));
		const StringView folder = FolderOf(local_path);

		if (!folder.IsEmpty())
		{
			CR_TRY(CreateFolders(folder));
		}

		return RenameFile(temp_path, local_path);
	}();

	if (!placed)
	{
		(void)RemoveFile(temp_path);
	}

	return placed;
}

struct StagedResolveFile
{
	String TempPath;
	String LocalPath;
	FileType Type;
};

Result<String> StageResolvedFile(const Workspace& workspace, StringView stored, const FileType& type)
{
	const String temp = workspace.MakeTempPath();
	const ELineEndings line_endings = ResolveLineEndings(workspace.GetConfig().LineEndings);
	Result<> written;

	if (type.Base == EFileTypeBase::Text && line_endings == ELineEndings::CRLF)
	{
		const String converted = ConvertLineEndings(stored, line_endings);
		written = WriteFileFlushed(temp.View(), AsBytes(converted.View()));
	}
	else
	{
		written = WriteFileFlushed(temp.View(), AsBytes(stored));
	}

	if (!written)
	{
		(void)RemoveFile(temp.View());

		return std::unexpected(std::move(written.error()));
	}

	return temp;
}

ClientResult<String> WriteContentToTemp(
	const Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	const ContentHash& id,
	uint64 size,
	bool as_text)
{
	const String temp = workspace.MakeTempPath();
	const bool to_crlf = as_text && ResolveLineEndings(workspace.GetConfig().LineEndings) == ELineEndings::CRLF;
	File file;
	CR_TRY(file.Open(temp.View(), File::EModType::Write, File::EDataType::Binary));
	ByteBuffer converted;
	ClientResult<DownloadStats> read = ReadContent(connection, cache, id, size, [&](ConstByteView bytes) -> Result<> {
		if (!to_crlf)
		{
			return file.WriteRaw(bytes.Data(), bytes.Size());
		}

		if (converted.Size() < bytes.Size() * 2)
		{
			converted.SetSize(bytes.Size() * 2, false);
		}

		const char* text = reinterpret_cast<const char*>(bytes.Data());
		char* out = reinterpret_cast<char*>(converted.Data());
		size_t written = 0;

		for (size_t index = 0; index < bytes.Size(); ++index)
		{
			if (text[index] == '\n')
			{
				out[written++] = '\r';
			}

			out[written++] = text[index];
		}

		return file.WriteRaw(out, written);
	});
	Result<> flushed = read ? file.Flush() : Result<>();
	Result<> closed = file.Close();

	if (!read || !flushed || !closed)
	{
		(void)RemoveFile(temp.View());

		if (!read)
		{
			return std::unexpected(std::move(read.error()));
		}

		if (!flushed)
		{
			return RemoteError(std::move(flushed.error()));
		}

		return RemoteError(std::move(closed.error()));
	}

	return temp;
}

struct MergeLabels
{
	String Yours;
	String Base;
	String Theirs;
};

ClientResult<String> RunMergeTool(
	const Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	StringView command,
	const ResolveItem& item,
	const Optional<FileRecord>& base,
	const ContentHash& theirs_id,
	uint64 theirs_size,
	const FileType& theirs_type,
	String& out_temp_path)
{
	if (command.Trimmed().IsEmpty())
	{
		return String("no merge tool is named; pass -MergeTool \"tool {Base} {Theirs} {Yours} {Out}\"");
	}

	const bool as_text = item.Opened.Type.Base == EFileTypeBase::Text && theirs_type.Base == EFileTypeBase::Text;
	CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(item.LocalStreamPath.View()));
	String base_path;

	if (base.HasValue() && !IsRemovingAction(base->Action) && base->Change != ChangeId(0))
	{
		CR_TRY_ASSIGN(base_path, WriteContentToTemp(workspace, connection, cache, base->ContentId, base->Size, as_text));
	}
	else
	{
		base_path = workspace.MakeTempPath();
		CR_TRY(WriteFileFlushed(base_path.View(), ConstByteView()));
	}

	ClientResult<String> theirs_path =
		WriteContentToTemp(workspace, connection, cache, theirs_id, theirs_size, as_text);

	if (!theirs_path)
	{
		(void)RemoveFile(base_path.View());

		return std::unexpected(std::move(theirs_path.error()));
	}

	const String out_path = workspace.MakeTempPath();
	auto clean_up = [&]() {
		(void)RemoveFile(base_path.View());
		(void)RemoveFile(theirs_path->View());
		(void)RemoveFile(out_path.View());
	};

	Result<Array<String>> words = ExpandMergeToolCommand(command, base_path.View(), theirs_path->View(), local.View(), out_path.View());

	if (!words)
	{
		clean_up();

		return String(words.error().Message());
	}

	const Array<String> args(words->Data() + 1, words->Size() - 1);
	Result<ChildProcess> started = ChildProcess::Start((*words)[0].View(), Span<const String>(args.Data(), args.Size()), workspace.GetRoot());

	if (!started)
	{
		clean_up();

		return Format("the merge tool '{}' didn't start: {}", (*words)[0], started.error().Message());
	}

	String line;
	String last_line;

	while (started->ReadLine(line))
	{
		if (!line.View().Trimmed().IsEmpty())
		{
			last_line = line;
		}
	}

	const Result<int32> exit = started->Wait();

	if (!exit || *exit != 0 || !FileExists(out_path.View()))
	{
		clean_up();
		const String code = exit ? Format("exited with {}", *exit) : String("died");

		if (exit && *exit == 0)
		{
			return String("the merge tool exited with 0 but wrote no {Out} file");
		}

		return last_line.IsEmpty() ? Format("the merge tool {}", code) : Format("the merge tool {}: {}", code, last_line);
	}

	(void)RemoveFile(base_path.View());
	(void)RemoveFile(theirs_path->View());
	out_temp_path = out_path;

	return String();
}

ClientResult<Array<FileRecord>> ResolveAll(Connection& connection, StringView stream, Span<const RevisionQuery> queries)
{
	Array<FileRecord> records;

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

String DescribeChoice(const ResolveItem& item, bool binary)
{
	if (item.Opened.Action == EFileAction::Delete)
	{
		return String("opened for delete and changed in the synced revision: -Yours keeps the delete, or revert the file to take theirs");
	}

	if (binary)
	{
		return String("binary files are never merged: use -Theirs, -Yours or -Tool");
	}

	return String("use -Theirs, -Yours, -Markers or -Tool");
}

} // namespace

EResolveMethod SelectResolveMethod(const FileType& type, EFileAction action, EResolveMode mode)
{
	if (action == EFileAction::Delete)
	{
		return mode == EResolveMode::Yours ? EResolveMethod::KeepYours : EResolveMethod::NeedsChoice;
	}

	const bool binary = type.Base == EFileTypeBase::Binary;

	switch (mode)
	{
	case EResolveMode::Auto:
		return binary ? EResolveMethod::NeedsChoice : EResolveMethod::Merge;
	case EResolveMode::Markers:
		return binary ? EResolveMethod::NeedsChoice : EResolveMethod::MergeWithMarkers;
	case EResolveMode::Theirs:
		return EResolveMethod::TakeTheirs;
	case EResolveMode::Yours:
		return EResolveMethod::KeepYours;
	case EResolveMode::Tool:
		return EResolveMethod::RunTool;
	}

	return EResolveMethod::NeedsChoice;
}

EResolveType GetResolveType(EResolveMethod method, size_t conflicts)
{
	switch (method)
	{
	case EResolveMethod::Merge:
		return conflicts == 0 ? EResolveType::Merged : EResolveType::None;
	case EResolveMethod::MergeWithMarkers:
		return conflicts == 0 ? EResolveType::Merged : EResolveType::Markers;
	case EResolveMethod::TakeTheirs:
		return EResolveType::Theirs;
	case EResolveMethod::KeepYours:
		return EResolveType::Yours;
	case EResolveMethod::RunTool:
		return EResolveType::Merged;
	case EResolveMethod::NeedsChoice:
		break;
	}

	return EResolveType::None;
}

Result<Array<String>> ExpandMergeToolCommand(StringView command, StringView base, StringView theirs, StringView yours, StringView out)
{
	Array<String> words;
	String word;
	bool in_word = false;
	bool quoted = false;

	for (size_t index = 0; index < command.Size(); ++index)
	{
		const char character = command[index];

		if (character == '"')
		{
			quoted = !quoted;
			in_word = true;
			continue;
		}

		if (!quoted && (character == ' ' || character == '\t'))
		{
			if (in_word)
			{
				words.PushBack(std::move(word));
				word = String();
				in_word = false;
			}

			continue;
		}

		if (character == '{')
		{
			const StringView rest = command.Substring(index);

			const struct
			{
				StringView Name;
				StringView Value;
			} placeholders[] = {{"{Base}", base}, {"{Theirs}", theirs}, {"{Yours}", yours}, {"{Out}", out}};

			bool replaced = false;

			for (const auto& placeholder : placeholders)
			{
				if (rest.StartsWith(placeholder.Name))
				{
					word.Append(placeholder.Value);
					index += placeholder.Name.Size() - 1;
					replaced = true;
					break;
				}
			}

			if (replaced)
			{
				in_word = true;
				continue;
			}
		}

		word.Append(character);
		in_word = true;
	}

	if (quoted)
	{
		return CR_MAKE_ERROR("The merge tool command '{}' has an unclosed quote", command);
	}

	if (in_word)
	{
		words.PushBack(std::move(word));
	}

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR("The merge tool command is empty");
	}

	return words;
}

ClientResult<ResolveFilesResult> ResolveFiles(Workspace& workspace, Connection& connection, const ResolveOptions& options)
{
	HaveList& have_list = workspace.GetHaveList();
	const String stream = workspace.GetConfig().Stream;
	Array<PathPattern> patterns;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(const Array<String> texts, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));

		for (const String& text : texts)
		{
			CR_TRY_ASSIGN(PathPattern pattern, PathPattern::Parse(text.View()));
			patterns.PushBack(std::move(pattern));
		}
	}

	auto in_scope = [&](const OpenedRow& row) {
		if (patterns.IsEmpty())
		{
			return true;
		}

		for (const PathPattern& pattern : patterns)
		{
			if (pattern.Matches(row.Path.View()) || (!row.MoveTarget.IsEmpty() && pattern.Matches(row.MoveTarget.View())))
			{
				return true;
			}
		}

		return false;
	};

	CR_TRY_ASSIGN(const Array<OpenedRow> opened_rows, have_list.GetOpened());
	CR_TRY_ASSIGN(const ChangeId workspace_base, have_list.GetBaseChange());
	Array<ResolveItem> items;
	Array<RevisionQuery> queries;

	for (const OpenedRow& row : opened_rows)
	{
		if (!in_scope(row))
		{
			continue;
		}

		ResolveItem item;
		item.Opened = row;
		item.bOwnBase = IsOpenedOnOwnBase(row);
		item.LocalStreamPath = row.Action == EFileAction::MoveDelete && !row.MoveTarget.IsEmpty() ? row.MoveTarget : row.Path;

		if (row.bNeedsResolve && (item.bOwnBase || row.Action == EFileAction::Add))
		{
			CR_TRY_ASSIGN(item.ShelfResolve, LoadPendingShelfResolve(workspace, item.LocalStreamPath.View()));
		}

		if (item.ShelfResolve.HasValue())
		{
			item.bNeedsResolve = true;

			if (item.ShelfResolve->BaseChange != ChangeId(0))
			{
				item.BaseQuery = queries.Size();
				queries.PushBack(RevisionQuery{row.Path, item.ShelfResolve->BaseChange, 0});
			}

			items.PushBack(std::move(item));
			continue;
		}

		if (!item.bOwnBase)
		{
			if (workspace_base != ChangeId(0))
			{
				item.CheckQuery = queries.Size();
				queries.PushBack(RevisionQuery{row.Path, workspace_base, 0});
			}

			items.PushBack(std::move(item));
			continue;
		}

		CR_TRY_ASSIGN(item.Have, have_list.Find(row.Path.View()));
		item.bNeedsResolve = (item.Have.HasValue() && item.Have->Change > row.BaseChange) || row.bNeedsResolve;

		if (item.bNeedsResolve && item.Have.HasValue())
		{
			item.BaseQuery = queries.Size();
			queries.PushBack(RevisionQuery{row.Path, row.BaseChange, 0});
		}
		else if (!item.bNeedsResolve && workspace_base > row.BaseChange && row.Action != EFileAction::Delete)
		{
			item.CheckQuery = queries.Size();
			queries.PushBack(RevisionQuery{row.Path, workspace_base, 0});
		}

		items.PushBack(std::move(item));
	}

	Array<FileRecord> records;

	if (!queries.IsEmpty())
	{
		CR_TRY_ASSIGN(records, ResolveAll(connection, stream.View(), Span<const RevisionQuery>(queries.Data(), queries.Size())));
	}

	ChunkCache own_cache;
	ChunkCache* cache = options.pCache;

	if (cache == nullptr)
	{
		CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize));
		cache = &own_cache;
	}

	ResolveFilesResult result;
	Array<ResolveFileEntry> entries;
	Array<Optional<StagedResolveFile>> staged;
	Array<String> shelf_resolve_clears;
	auto discard_staged = [&](size_t from) {
		for (size_t index = from; index < staged.Size(); ++index)
		{
			if (staged[index].HasValue() && !staged[index]->TempPath.IsEmpty())
			{
				(void)RemoveFile(staged[index]->TempPath.View());
			}
		}
	};

	ClientResult<> stage_result = [&]() -> ClientResult<> {
		for (const ResolveItem& item : items)
		{
			const OpenedRow& row = item.Opened;

			if (!item.bOwnBase && !item.ShelfResolve.HasValue())
			{
				if (item.CheckQuery == kNoQuery)
				{
					continue;
				}

				const FileRecord& found = records[item.CheckQuery];

				if (IsRemovingAction(found.Action) || found.Change == ChangeId(0))
				{
					continue;
				}

				ResolvedFile& file = result.Files.EmplaceBack();
				file.StreamPath = row.Path;
				file.LocalStreamPath = item.LocalStreamPath;
				file.Outcome = EResolveOutcome::AddedByOther;
				file.TheirsChange = found.Change;
				file.Detail = Format("someone else added {} at change {}; revert the add, sync, and check the file out to change it", row.Path, found.Change);
				continue;
			}

			if (!item.bNeedsResolve)
			{
				if (item.CheckQuery == kNoQuery)
				{
					continue;
				}

				const FileRecord& found = records[item.CheckQuery];

				if (!IsRemovingAction(found.Action) || found.Change <= row.BaseChange)
				{
					continue;
				}

				ResolvedFile& file = result.Files.EmplaceBack();
				file.StreamPath = row.Path;
				file.LocalStreamPath = item.LocalStreamPath;
				file.Outcome = EResolveOutcome::TheirsDeleted;
				file.BaseChange = row.BaseChange;
				file.TheirsChange = found.Change;
				file.Detail = Format("deleted at change {} while opened for {}; this can't be resolved yet, revert the file to accept the delete", found.Change, row.Action);
				continue;
			}

			ResolvedFile& file = result.Files.EmplaceBack();
			file.StreamPath = row.Path;
			file.LocalStreamPath = item.LocalStreamPath;
			file.BaseChange = item.ShelfResolve.HasValue() ? item.ShelfResolve->BaseChange : row.BaseChange;

			if (!item.ShelfResolve.HasValue() && !item.Have.HasValue())
			{
				file.Outcome = EResolveOutcome::NeedsChoice;
				file.Detail = String("marked as needing resolve, but the workspace has no revision of it; sync it first");
				continue;
			}

			const ContentHash theirs_id = item.ShelfResolve.HasValue() ? item.ShelfResolve->ContentId : item.Have->ContentId;
			const uint64 theirs_size = item.ShelfResolve.HasValue() ? item.ShelfResolve->Size : item.Have->StoredSize;
			const FileType theirs_type = item.ShelfResolve.HasValue() ? item.ShelfResolve->Type : item.Have->Type;
			const Optional<FileRecord> base = item.BaseQuery != kNoQuery ? Optional<FileRecord>(records[item.BaseQuery]) : Optional<FileRecord>();
			file.TheirsChange = item.ShelfResolve.HasValue()
			                        ? item.ShelfResolve->TargetBase
			                        : std::max(item.Have->Change, row.BaseChange);
			const bool binary = row.Type.Base == EFileTypeBase::Binary || theirs_type.Base == EFileTypeBase::Binary;
			FileType decided = row.Type;

			if (binary)
			{
				decided.Base = EFileTypeBase::Binary;
			}

			const EResolveMethod method = SelectResolveMethod(decided, row.Action, options.Mode);
			CR_TRY_ASSIGN(const DepotPath depot_path, workspace.ToDepotPath(row.Path.View()));
			const String depot_text(depot_path.View());
			Optional<StagedResolveFile> replacement;

			switch (method)
			{
			case EResolveMethod::NeedsChoice:
				file.Outcome = EResolveOutcome::NeedsChoice;
				file.Detail = DescribeChoice(item, binary);
				continue;
			case EResolveMethod::KeepYours:
				break;
			case EResolveMethod::TakeTheirs:
			{
				CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(item.LocalStreamPath.View()));
				CR_TRY_ASSIGN(
					const String temp,
					WriteContentToTemp(workspace, connection, cache, theirs_id, theirs_size, !binary));
				replacement = StagedResolveFile{temp, local, row.Type};
				break;
			}
			case EResolveMethod::Merge:
			case EResolveMethod::MergeWithMarkers:
			{
				CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(item.LocalStreamPath.View()));

				if (!FileExists(local.View()))
				{
					file.Outcome = EResolveOutcome::NeedsChoice;
					file.Detail = Format("{} is missing from disk, so there is nothing to merge into; use -Theirs or revert it", item.LocalStreamPath);
					continue;
				}

				String base_text;

				if (base.HasValue() && !IsRemovingAction(base->Action) && base->Change != ChangeId(0))
				{
					CR_TRY_ASSIGN(base_text, ReadContentText(connection, cache, base->ContentId, base->Size));
				}

				CR_TRY_ASSIGN(const String theirs_text, ReadContentText(connection, cache, theirs_id, theirs_size));
				Result<String> yours_text = ReadStoredText(local.View(), row.Type);

				if (!yours_text)
				{
					return RemoteError(CR_MAKE_ERROR("{} can't be read: {}", item.LocalStreamPath, yours_text.error().Message()));
				}

				MergeLabels labels;
				labels.Yours = Format("{} (local, opened at {})", depot_text, file.BaseChange);
				labels.Base = Format("{}@{}", depot_text, file.BaseChange);
				labels.Theirs = item.ShelfResolve.HasValue()
				                    ? Format("{}@{}", depot_text, item.ShelfResolve->ShelfChange)
				                    : Format("{}@{}", depot_text, item.Have->Change);
				MergeSettings settings;
				settings.YoursLabel = labels.Yours.View();
				settings.BaseLabel = labels.Base.View();
				settings.TheirsLabel = labels.Theirs.View();
				settings.LineEndings = ELineEndings::LF;
				const MergeResult merged = MergeText(base_text.View(), yours_text->View(), theirs_text.View(), settings);
				file.ConflictCount = merged.GetConflictCount();

				if (method == EResolveMethod::Merge && merged.HasConflicts())
				{
					file.Outcome = EResolveOutcome::Conflicts;
					file.Detail = item.ShelfResolve.HasValue()
					                  ? Format("{} conflict(s) between yours and {}; left needing resolve: use -Markers to edit them in the file, or -Theirs, -Yours or -Tool", file.ConflictCount, item.ShelfResolve->ShelfChange)
					                  : Format("{} conflict(s) between yours and {}; left needing resolve: use -Markers to edit them in the file, or -Theirs, -Yours or -Tool", file.ConflictCount, item.Have->Change);
					continue;
				}

				Result<String> temp = StageResolvedFile(workspace, merged.Text.View(), row.Type);

				if (!temp)
				{
					return RemoteError(CR_MAKE_ERROR("{} can't be written: {}", item.LocalStreamPath, temp.error().Message()));
				}

				replacement = StagedResolveFile{std::move(*temp), local, row.Type};
				break;
			}
			case EResolveMethod::RunTool:
			{
				CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(item.LocalStreamPath.View()));
				const StringView tool_cmd = !options.MergeTool.IsEmpty()
					? options.MergeTool
					: workspace.GetConfig().FindMergeTool(item.LocalStreamPath.View());
				String out_temp;
				CR_TRY_ASSIGN(
					const String failure,
					RunMergeTool(
						workspace,
						connection,
						cache,
						tool_cmd,
						item,
						base,
						theirs_id,
						theirs_size,
						theirs_type,
						out_temp));

				if (!failure.IsEmpty())
				{
					file.Outcome = EResolveOutcome::ToolFailed;
					file.Detail = failure;
					continue;
				}

				replacement = StagedResolveFile{std::move(out_temp), local, row.Type};
				break;
			}
			}

			file.How = GetResolveType(method, file.ConflictCount);
			file.Outcome = EResolveOutcome::Resolved;

			if (file.How == EResolveType::Markers)
			{
				file.Detail = Format("{} conflict marker block(s) written into the file; fix them before submitting", file.ConflictCount);
			}

			entries.PushBack(ResolveFileEntry{row.Path, file.TheirsChange, file.How});
			staged.PushBack(std::move(replacement));
			shelf_resolve_clears.PushBack(item.ShelfResolve.HasValue() ? MakeShelfResolveTextKey(item.LocalStreamPath.View()) : String());
		}

		return {};
	}();

	if (!stage_result)
	{
		discard_staged(0);

		return std::unexpected(std::move(stage_result.error()));
	}

	for (size_t start = 0; start < entries.Size(); start += kMaxOpenedRecordsPerFrame)
	{
		const size_t end = std::min(entries.Size(), start + kMaxOpenedRecordsPerFrame);
		RecordResolveRequest request;

		for (size_t index = start; index < end; ++index)
		{
			request.Files.PushBack(entries[index]);
		}

		ClientResult<RecordResolveResponse> recorded = connection.Request<RecordResolveResponse>(request);

		if (!recorded)
		{
			discard_staged(start);
			RemoteError error = std::move(recorded.error());

			return RemoteError(error.Code(), Format("The server didn't record the resolve, so no local file was changed: {}", error.Message()))
			    .WithPaths(error.Paths());
		}

		for (size_t index = start; index < end; ++index)
		{
			if (!staged[index].HasValue())
			{
				continue;
			}

			Result<> placed = ReplaceLocalFile(staged[index]->TempPath.View(), staged[index]->LocalPath.View(), staged[index]->Type);
			staged[index]->TempPath = String();

			if (!placed)
			{
				discard_staged(index + 1);
				HaveListBatch error_batch;

				for (const OpenedRecord& record : recorded->Files)
				{
					error_batch.OpenedUpserts.PushBack(ToOpenedRow(record));
				}

				for (size_t clear_index = start; clear_index < end; ++clear_index)
				{
					if (!shelf_resolve_clears[clear_index].IsEmpty())
					{
						error_batch.TextClears.PushBack(shelf_resolve_clears[clear_index]);
					}
				}

				(void)have_list.Apply(error_batch);

				return RemoteError(CR_MAKE_ERROR("{} can't be written: {}", entries[index].StreamPath, placed.error().Message()));
			}
		}

		HaveListBatch finish_batch;

		for (const OpenedRecord& record : recorded->Files)
		{
			finish_batch.OpenedUpserts.PushBack(ToOpenedRow(record));
		}

		for (size_t index = start; index < end; ++index)
		{
			if (!shelf_resolve_clears[index].IsEmpty())
			{
				finish_batch.TextClears.PushBack(shelf_resolve_clears[index]);
			}
		}

		CR_TRY(have_list.Apply(finish_batch));
	}

	std::sort(result.Files.begin(), result.Files.end(), [](const ResolvedFile& left, const ResolvedFile& right) {
		return FoldPathCase(left.StreamPath.View()) < FoldPathCase(right.StreamPath.View());
	});

	return result;
}

} // namespace CR

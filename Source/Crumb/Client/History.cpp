// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/History.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/TextParsing.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Transfer.hpp>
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

ClientResult<String> ReadRevisionText(Connection& connection, const ContentHash& content_id, uint64 size)
{
	String text;
	text.Reserve(static_cast<size_t>(size));
	CR_TRY(ReadContent(connection, nullptr, content_id, size, [&](ConstByteView bytes) -> Result<> {
		text.Append(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

		return {};
	}));

	return text;
}

Result<> WriteWorkspaceContent(
	const Workspace& workspace,
	Connection& connection,
	StringView stream_path,
	const ContentHash& content_id,
	uint64 size,
	const FileType& type)
{
	CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(stream_path));
	const StringView folder = FolderOf(local.View());

	if (!folder.IsEmpty())
	{
		CR_TRY(CreateFolders(folder));
	}

	const bool to_crlf = type.Base == EFileTypeBase::Text &&
	                     ResolveLineEndings(workspace.GetConfig().LineEndings) == ELineEndings::CRLF;
	const String temp = workspace.MakeTempPath();
	File file;
	CR_TRY(file.Open(temp.View(), File::EModType::Write, File::EDataType::Binary));
	ClientResult<DownloadStats> read = ReadContent(connection, nullptr, content_id, size, [&](ConstByteView bytes) -> Result<> {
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

	CR_TRY(SetFileExecutable(temp.View(), type.HasFlag(EFileTypeFlags::Executable)));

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

	// Walk from oldest revision forward (skipping revisions before the latest delete/re-add).
	size_t oldest_live = 0;

	for (size_t index = 0; index < log.Size(); ++index)
	{
		if (IsRemovingAction(log[index].Revision.Action))
		{
			break;
		}

		oldest_live = index;
	}

	String prev_text;
	Array<AnnotatedLine> prev_lines;

	for (size_t rev_index = oldest_live + 1; rev_index > 0; --rev_index)
	{
		const RevisionRecord& rev = log[rev_index - 1].Revision;

		if (rev.ContentId.IsZero() || rev.Type.Base == EFileTypeBase::Binary)
		{
			continue;
		}

		CR_TRY_ASSIGN(String curr_text, ReadRevisionText(connection, rev.ContentId, rev.Size));
		NormalizeLineEndingsInPlace(curr_text);
		const Array<StringView> curr_views = SplitLinesKeepText(curr_text.View());
		const String summary(FirstLineOf(rev.Description.View()));

		Array<AnnotatedLine> next_lines;
		next_lines.Reserve(curr_views.Size());

		if (prev_lines.IsEmpty())
		{
			for (size_t i = 0; i < curr_views.Size(); ++i)
			{
				next_lines.PushBack(AnnotatedLine{
					static_cast<uint32>(i + 1),
					rev.Change,
					rev.UserName,
					rev.Time,
					summary,
					String(curr_views[i])});
			}
		}
		else
		{
			const Array<DiffEdit> edits = DiffText(prev_text.View(), curr_text.View());
			size_t old_pos = 0;
			size_t new_pos = 0;

			auto copy_unchanged = [&](size_t count) {
				for (size_t k = 0; k < count && old_pos < prev_lines.Size() && new_pos < curr_views.Size(); ++k)
				{
					AnnotatedLine line = prev_lines[old_pos++];
					line.LineNumber = static_cast<uint32>(new_pos + 1);
					line.Text = String(curr_views[new_pos++]);
					next_lines.PushBack(std::move(line));
				}
			};

			for (const DiffEdit& edit : edits)
			{
				if (edit.OtherStart > new_pos)
				{
					copy_unchanged(edit.OtherStart - new_pos);
				}

				old_pos = edit.BaseStart + edit.BaseCount;

				for (size_t k = 0; k < edit.OtherCount && new_pos < curr_views.Size(); ++k)
				{
					next_lines.PushBack(AnnotatedLine{
						static_cast<uint32>(new_pos + 1),
						rev.Change,
						rev.UserName,
						rev.Time,
						summary,
						String(curr_views[new_pos++])});
				}
			}

			if (new_pos < curr_views.Size())
			{
				copy_unchanged(curr_views.Size() - new_pos);
			}
		}

		prev_text = std::move(curr_text);
		prev_lines = std::move(next_lines);
	}

	result.Lines = std::move(prev_lines);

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

	for (const FileRecord& file : described.Files)
	{
		if (!matches_filter(file.StreamPath.View()))
		{
			continue;
		}

		if (file.Action == EFileAction::Add || file.Action == EFileAction::Branch || file.Action == EFileAction::MoveAdd)
		{
			const String paths[] = {file.StreamPath};
			DeleteOptions del_opts;
			del_opts.Paths = Span<const String>(paths, 1);
			del_opts.Change = options.TargetChange;
			ClientResult<OpeningResult> deleted = DeleteFiles(workspace, connection, del_opts);

			if (!deleted)
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("delete"), String(deleted.error().Message()), false});
			}
			else if (!deleted->Refused.IsEmpty())
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("delete"), Format("refused ({})", deleted->Refused[0].Refusal), false});
			}
			else
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("delete"), Format("undo {} of @{}", file.Action, options.Change), !deleted->Opened.IsEmpty()});
			}
		}
		else if (file.Action == EFileAction::Delete || file.Action == EFileAction::MoveDelete)
		{
			if (prev_change == ChangeId(0))
			{
				continue;
			}

			ResolveRevisionsRequest resolve;
			resolve.Stream = workspace.GetConfig().Stream;
			RevisionQuery& query = resolve.Queries.EmplaceBack();
			query.StreamPath = file.StreamPath;
			query.AtChange = prev_change;
			CR_TRY_ASSIGN(const ResolveRevisionsResponse resolved, connection.Request<ResolveRevisionsResponse>(resolve));

			if (resolved.Files.IsEmpty() || resolved.Files[0].ContentId.IsZero())
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("add"), String("no previous content available"), false});
				continue;
			}

			const FileRecord& prev = resolved.Files[0];
			CR_TRY(WriteWorkspaceContent(workspace, connection, file.StreamPath.View(), prev.ContentId, prev.Size, prev.Type));
			const String paths[] = {file.StreamPath};
			AddFilesOptions add_opts;
			add_opts.Paths = Span<const String>(paths, 1);
			add_opts.Type = prev.Type;
			add_opts.Change = options.TargetChange;
			ClientResult<AddFilesResult> added = AddFiles(workspace, connection, add_opts);

			if (!added)
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("add"), String(added.error().Message()), false});
			}
			else
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("add"), Format("restored from @{}", prev_change), !added->Added.IsEmpty()});
			}
		}
		else if (file.Action == EFileAction::Edit || file.Action == EFileAction::Integrate)
		{
			if (prev_change == ChangeId(0))
			{
				continue;
			}

			ResolveRevisionsRequest resolve;
			resolve.Stream = workspace.GetConfig().Stream;
			RevisionQuery& query = resolve.Queries.EmplaceBack();
			query.StreamPath = file.StreamPath;
			query.AtChange = prev_change;
			CR_TRY_ASSIGN(const ResolveRevisionsResponse resolved, connection.Request<ResolveRevisionsResponse>(resolve));

			if (resolved.Files.IsEmpty() || resolved.Files[0].ContentId.IsZero())
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("edit"), String("no previous content available"), false});
				continue;
			}

			const FileRecord& prev = resolved.Files[0];
			const String paths[] = {file.StreamPath};
			CheckoutOptions co_opts;
			co_opts.Paths = Span<const String>(paths, 1);
			co_opts.Change = options.TargetChange;
			co_opts.bSyncFirst = true;
			co_opts.Transfer = options.Transfer;
			ClientResult<CheckoutResult> checked = CheckoutFiles(workspace, connection, co_opts);

			if (!checked)
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("edit"), String(checked.error().Message()), false});
				continue;
			}

			if (!checked->Refused.IsEmpty())
			{
				result.Files.PushBack(UndoFileResult{file.StreamPath, String("edit"), Format("refused ({})", checked->Refused[0].Refusal), false});
				continue;
			}

			CR_TRY(WriteWorkspaceContent(workspace, connection, file.StreamPath.View(), prev.ContentId, prev.Size, prev.Type));
			result.Files.PushBack(UndoFileResult{file.StreamPath, String("edit"), Format("rolled back to @{}", prev_change), true});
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

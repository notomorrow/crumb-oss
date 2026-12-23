// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/CliOutput.hpp>

#include <Core/Format.hpp>
#include <Core/Json/JSON.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Client/PendingChanges.hpp>

#include <ctime>

namespace CR::Cli {

namespace {

String Lowercase(StringView text)
{
	String lowered(text);

	for (size_t index = 0; index < lowered.Size(); ++index)
	{
		const char character = lowered[index];

		if (character >= 'A' && character <= 'Z')
		{
			lowered[index] = static_cast<char>(character - 'A' + 'a');
		}
	}

	return lowered;
}

String ActionWord(EFileAction action)
{
	return Lowercase(GetEnum<EFileAction>().NameOf(action));
}

} // namespace

String FormatOutputLine(const OutputLine& line)
{
	if (line.Detail.IsEmpty())
	{
		return Format("{} {}\n", line.State, line.Path);
	}

	return Format("{} {} {}\n", line.State, line.Path, line.Detail);
}

String FormatOutputLineJson(const OutputLine& line)
{
	JSONObject object;
	object.Set("state", JSONValue(line.State.View()));
	object.Set("path", JSONValue(line.Path.View()));
	object.Set("detail", JSONValue(line.Detail.View()));
	String text = WriteJSON(JSONValue(std::move(object)));
	text.Append("\n");

	return text;
}

String FormatOutputLines(Span<const OutputLine> lines, bool json)
{
	String text;

	for (const OutputLine& line : lines)
	{
		text.Append((json ? FormatOutputLineJson(line) : FormatOutputLine(line)).View());
	}

	return text;
}

String FormatByteSize(uint64 bytes)
{
	if (bytes < kKiB)
	{
		return Format("{} B", bytes);
	}

	if (bytes < kMiB)
	{
		return Format("{:.1f} KiB", static_cast<float64>(bytes) / static_cast<float64>(kKiB));
	}

	if (bytes < kGiB)
	{
		return Format("{:.1f} MiB", static_cast<float64>(bytes) / static_cast<float64>(kMiB));
	}

	return Format("{:.2f} GiB", static_cast<float64>(bytes) / static_cast<float64>(kGiB));
}

String FormatUtcTime(uint64 seconds)
{
	const std::time_t time = static_cast<std::time_t>(seconds);
	std::tm parts{};

#if CR_PLATFORM_WINDOWS
	const bool ok = gmtime_s(&parts, &time) == 0;
#else
	const bool ok = gmtime_r(&time, &parts) != nullptr;
#endif

	if (!ok)
	{
		return Format("{}", seconds);
	}

	return Format(
		"{:04}-{:02}-{:02} {:02}:{:02}:{:02}",
		parts.tm_year + 1900,
		parts.tm_mon + 1,
		parts.tm_mday,
		parts.tm_hour,
		parts.tm_min,
		parts.tm_sec);
}

StringView FirstLine(StringView text)
{
	const size_t end = text.Find('\n');

	return (end == kInvalidIndex ? text : text.Substring(0, end)).Trimmed();
}

StringView GetSyncActionWord(ESyncAction action)
{
	switch (action)
	{
	case ESyncAction::Add:
		return "added";
	case ESyncAction::Update:
		return "updated";
	case ESyncAction::Delete:
		return "deleted";
	case ESyncAction::Refresh:
		return "refreshed";
	case ESyncAction::SkipOpened:
		return "skipped";
	case ESyncAction::Blocked:
		return "blocked";
	case ESyncAction::Unchanged:
		return "unchanged";
	}

	return "unknown";
}

StringView GetFileStateWord(EWorkspaceFileState state)
{
	switch (state)
	{
	case EWorkspaceFileState::Unchanged:
		return "unchanged";
	case EWorkspaceFileState::Opened:
		return "opened";
	case EWorkspaceFileState::Hijacked:
		return "hijacked";
	case EWorkspaceFileState::Missing:
		return "missing";
	case EWorkspaceFileState::Untracked:
		return "untracked";
	}

	return "unknown";
}

Array<OutputLine> DescribeAddResult(const AddFilesResult& result)
{
	Array<OutputLine> lines;

	for (const AddedFile& file : result.Added)
	{
		lines.PushBack(OutputLine{String("add"), file.StreamPath, file.Type.ToString()});
	}

	for (const SkippedFile& file : result.Skipped)
	{
		lines.PushBack(OutputLine{String("skipped"), file.Path, file.Reason});
	}

	return lines;
}

Array<OutputLine> DescribeRevertResult(Span<const RevertedFile> files)
{
	Array<OutputLine> lines;

	for (const RevertedFile& file : files)
	{
		lines.PushBack(OutputLine{String("reverted"), file.StreamPath, Format("was opened for {}", ActionWord(file.Action))});
	}

	return lines;
}

Array<OutputLine> DescribeSubmitResult(const SubmitChangeResult& result)
{
	Array<OutputLine> lines;

	for (const SubmittedFile& file : result.Files)
	{
		lines.PushBack(OutputLine{String(ActionWord(file.Action)), file.StreamPath, Format("@{} {} {}", result.Change, file.Type, FormatByteSize(file.Size))});
	}

	for (const String& path : result.Unchanged)
	{
		lines.PushBack(OutputLine{String("reverted"), path, String("unchanged, left out of the change")});
	}

	String detail = Format(
		"submitted {} file(s) | {} chunk(s) were missing on the server | {} chunks sent ({} raw, {} sent)",
		result.Files.Size(),
		result.MissingChunks,
		result.Upload.ChunksSent,
		FormatByteSize(result.Upload.RawBytes),
		FormatByteSize(result.Upload.WireBytes));

	if (result.bResumed)
	{
		detail.Append(", resuming an earlier submit");
	}

	if (result.bAlreadyCommitted)
	{
		detail.Append(", already committed on the server");
	}

	lines.PushBack(OutputLine{String("change"), Format("{}", result.Change), detail});

	return lines;
}

Array<OutputLine> DescribeSyncResult(const SyncFilesResult& result)
{
	Array<OutputLine> lines;
	uint64 fetched = 0;

	for (const SyncFileAction& file : result.Files)
	{
		String detail;

		if (!file.Reason.IsEmpty())
		{
			detail = file.Reason;
		}
		else if (file.Target.HasValue())
		{
			detail = Format("@{}", file.Target->Change);
		}

		if (file.Action == ESyncAction::Add || file.Action == ESyncAction::Update)
		{
			++fetched;
		}

		const StringView word = file.Action == ESyncAction::SkipOpened ? GetOpenedSyncWord(file.Opened) : GetSyncActionWord(file.Action);
		lines.PushBack(OutputLine{String(word), file.StreamPath, detail});
	}

	if (!result.ScheduleError.IsEmpty())
	{
		lines.PushBack(OutputLine{String("warning"), String("ScheduleResolve"), Format("the server wasn't told which files need resolve ({}); submit tells it again", result.ScheduleError)});
	}

	size_t changed = 0;

	for (const SyncFileAction& file : result.Files)
	{
		if (file.Action == ESyncAction::Add || file.Action == ESyncAction::Update || file.Action == ESyncAction::Delete || file.Action == ESyncAction::Refresh)
		{
			++changed;
		}
	}

	String detail = result.bPreview ? Format("preview: {} file(s) would change, {} to fetch", changed, fetched)
	                                : Format("{} file(s) changed, {} fetched, {} chunk(s) from the server ({}), {} from the cache", changed, result.Download.FilesPlaced, result.Download.ChunksFetched, FormatByteSize(result.Download.RawBytes), result.Download.ChunksFromCache);
	lines.PushBack(OutputLine{String("synced"), Format("@{}", result.Target), detail});

	return lines;
}

Array<OutputLine> DescribeStatus(const WorkspaceScan& scan)
{
	Array<OutputLine> lines;

	for (const WorkspaceFileStatus& file : scan.Files)
	{
		String detail;

		switch (file.State)
		{
		case EWorkspaceFileState::Opened:
			detail = file.Opened.HasValue() ? Format("for {}", ActionWord(file.Opened->Action)) : String();

			if (file.bNeedsResolve)
			{
				detail.Append(", needs resolve");
			}

			break;
		case EWorkspaceFileState::Untracked:
			if (file.bBadName)
			{
				detail = String("bad-name: the depot refuses this name, so it can't be added");
			}
			else if (!file.MoveSource.IsEmpty())
			{
				detail = Format("moved from {}", file.MoveSource);
			}

			break;
		case EWorkspaceFileState::Missing:
			detail = file.MoveTarget.IsEmpty() ? String() : Format("moved to {}", file.MoveTarget);
			break;
		case EWorkspaceFileState::Hijacked:
			detail = String("changed without checkout");
			break;
		default:
			break;
		}

		lines.PushBack(OutputLine{String(GetFileStateWord(file.State)), file.StreamPath, detail});
	}

	return lines;
}

Array<OutputLine> DescribeLog(Span<const ChangeRecord> changes)
{
	Array<OutputLine> lines;

	for (const ChangeRecord& change : changes)
	{
		lines.PushBack(OutputLine{String("change"), Format("{}", change.Change), Format("{} by {}@{} '{}'", FormatUtcTime(change.Time), change.UserName, change.WorkspaceName, FirstLine(change.Description.View()))});
	}

	return lines;
}

Array<OutputLine> DescribeChangeLines(const ChangeDescription& description)
{
	Array<OutputLine> lines;
	const ChangeRecord& change = description.Change;
	const String change_text = Format("{}", change.Change);
	lines.PushBack(OutputLine{String("change"), change_text, Format("{} by {}@{} in {}", FormatUtcTime(change.Time), change.UserName, change.WorkspaceName, change.Stream)});

	StringView remaining = change.Description.View().Trimmed();

	if (remaining.IsEmpty())
	{
		lines.PushBack(OutputLine{String("description"), change_text, String()});
	}
	else
	{
		while (true)
		{
			const size_t newline = remaining.Find('\n');
			StringView part = newline == kInvalidIndex ? remaining : remaining.Substring(0, newline);

			if (part.EndsWith("\r"))
			{
				part = part.Substring(0, part.Size() - 1);
			}

			lines.PushBack(OutputLine{String("description"), change_text, String(part)});

			if (newline == kInvalidIndex)
			{
				break;
			}

			remaining = remaining.Substring(newline + 1);
		}
	}

	for (const FileRecord& file : description.Files)
	{
		lines.PushBack(OutputLine{ActionWord(file.Action), file.StreamPath, Format("{} {} {}", file.Type, FormatByteSize(file.Size), file.ContentId)});
	}

	return lines;
}

Array<OutputLine> DescribeCreatedWorkspace(const CreateWorkspaceResult& result)
{
	Array<OutputLine> lines;
	lines.PushBack(OutputLine{String(result.bCreatedOnServer ? "created" : "exists"), result.Record.Spec.Name, Format("{} at {}", result.Record.Spec.Stream, result.Root)});

	return lines;
}

String DescribeRefusal(const OpenedRecord& record, bool offer_sync)
{
	switch (record.Refusal)
	{
	case EErrorCode::LockedByOther:
		return Format("locked by {}@{} since {}", record.LockUserName, record.LockWorkspaceName, FormatUtcTime(record.LockTime));
	case EErrorCode::OutOfDate:
		return offer_sync ? Format("exclusive and behind head @{}. changes need to be synced, or use -Sync", record.HeadChange)
		                  : Format("exclusive and behind head @{}. changes need to be synced.", record.HeadChange);
	case EErrorCode::NotFound:
		return String("opened for add, so there is no file to lock yet");
	default:
		return Format("refused ({})", record.Refusal);
	}
}

String DescribeOpenedDetail(const OpenedRecord& record)
{
	String detail = Format("in {}", FormatPendingChangeId(record.Change));

	if (!record.MoveSource.IsEmpty())
	{
		detail.Append(Format(", moved from {}", record.MoveSource).View());
	}

	if (!record.MoveTarget.IsEmpty())
	{
		detail.Append(Format(", moved to {}", record.MoveTarget).View());
	}

	if (record.bLocked)
	{
		detail.Append(", locked");
	}

	if (record.bNeedsResolve)
	{
		detail.Append(", needs resolve");
	}
	else if (record.HeadChange != ChangeId(0) && record.BaseChange != ChangeId(0) && record.BaseChange < record.HeadChange)
	{
		detail.Append(Format(", behind head @{}", record.HeadChange).View());
	}

	return detail;
}

namespace {

void AppendOpenedLines(Array<OutputLine>& lines, Span<const OpenedRecord> opened)
{
	for (const OpenedRecord& record : opened)
	{
		lines.PushBack(OutputLine{ActionWord(record.Action), record.StreamPath, DescribeOpenedDetail(record)});
	}
}

void AppendRefusedLines(Array<OutputLine>& lines, Span<const OpenedRecord> refused, bool offer_sync = false)
{
	for (const OpenedRecord& record : refused)
	{
		lines.PushBack(OutputLine{String("refused"), record.StreamPath, DescribeRefusal(record, offer_sync)});
	}
}

void AppendSkippedLines(Array<OutputLine>& lines, Span<const SkippedFile> skipped)
{
	for (const SkippedFile& file : skipped)
	{
		lines.PushBack(OutputLine{String("skipped"), file.Path, file.Reason});
	}
}

} // namespace

Array<OutputLine> DescribeOpeningResult(const OpeningResult& result)
{
	Array<OutputLine> lines;
	AppendOpenedLines(lines, Span<const OpenedRecord>(result.Opened.Data(), result.Opened.Size()));
	AppendRefusedLines(lines, Span<const OpenedRecord>(result.Refused.Data(), result.Refused.Size()));
	AppendSkippedLines(lines, Span<const SkippedFile>(result.Skipped.Data(), result.Skipped.Size()));

	return lines;
}

Array<OutputLine> DescribeCheckoutResult(const CheckoutResult& result)
{
	Array<OutputLine> lines;

	for (const String& path : result.Synced)
	{
		lines.PushBack(OutputLine{String("synced"), path, String("brought to head before checkout")});
	}

	AppendOpenedLines(lines, Span<const OpenedRecord>(result.Opened.Data(), result.Opened.Size()));
	AppendRefusedLines(lines, Span<const OpenedRecord>(result.Refused.Data(), result.Refused.Size()), true);
	AppendSkippedLines(lines, Span<const SkippedFile>(result.Skipped.Data(), result.Skipped.Size()));

	return lines;
}

Array<OutputLine> DescribeMoveResult(const MoveResult& result)
{
	Array<OutputLine> lines;

	for (const MovedFileRecord& moved : result.Moved)
	{
		lines.PushBack(OutputLine{String("moved"), moved.Target.StreamPath, DescribeOpenedDetail(moved.Target)});
	}

	AppendRefusedLines(lines, Span<const OpenedRecord>(result.Refused.Data(), result.Refused.Size()));
	AppendSkippedLines(lines, Span<const SkippedFile>(result.Skipped.Data(), result.Skipped.Size()));

	return lines;
}

Array<OutputLine> DescribeRevertFilesResult(const RevertFilesResult& result)
{
	Array<OutputLine> lines;

	for (const RevertedFile& file : result.Reverted)
	{
		String detail = Format("was opened for {}", ActionWord(file.Action));

		if (file.bFetched)
		{
			detail.Append(", restored from the server");
		}

		lines.PushBack(OutputLine{String("reverted"), file.StreamPath, detail});
	}

	AppendSkippedLines(lines, Span<const SkippedFile>(result.Skipped.Data(), result.Skipped.Size()));

	return lines;
}

Array<OutputLine> DescribeLockResult(const LockFilesResult& result)
{
	Array<OutputLine> lines;

	for (const OpenedRecord& record : result.Locked)
	{
		lines.PushBack(OutputLine{String("locked"), record.StreamPath, DescribeOpenedDetail(record)});
	}

	AppendRefusedLines(lines, Span<const OpenedRecord>(result.Refused.Data(), result.Refused.Size()));

	return lines;
}

Array<OutputLine> DescribeUnlockResult(const UnlockFilesResult& result)
{
	Array<OutputLine> lines;

	for (const OpenedRecord& record : result.Unlocked)
	{
		lines.PushBack(OutputLine{String("unlocked"), record.StreamPath, DescribeOpenedDetail(record)});
	}

	for (const OpenedRecord& record : result.Broken)
	{
		lines.PushBack(OutputLine{String("broken"), record.StreamPath, Format("reverted the {} {}@{} had open", ActionWord(record.Action), record.UserName, record.WorkspaceName)});
	}

	return lines;
}

Array<OutputLine> DescribeReconcileResult(const ReconcileResult& result)
{
	Array<OutputLine> lines;

	if (result.bPreview)
	{
		for (const ReconcileEntry& entry : result.Planned)
		{
			String detail("would open");

			if (!entry.MoveSource.IsEmpty())
			{
				detail.Append(Format(", moved from {}", entry.MoveSource).View());
			}

			if (!entry.MoveTarget.IsEmpty())
			{
				detail.Append(Format(", moved to {}", entry.MoveTarget).View());
			}

			lines.PushBack(OutputLine{ActionWord(entry.Action), entry.StreamPath, detail});
		}
	}
	else
	{
		AppendOpenedLines(lines, Span<const OpenedRecord>(result.Opened.Data(), result.Opened.Size()));
	}

	AppendRefusedLines(lines, Span<const OpenedRecord>(result.Refused.Data(), result.Refused.Size()));
	AppendSkippedLines(lines, Span<const SkippedFile>(result.Skipped.Data(), result.Skipped.Size()));

	return lines;
}

Array<OutputLine> DescribeOpenedList(Span<const OpenedRecord> records, bool all_workspaces)
{
	Array<OutputLine> lines;

	for (const OpenedRecord& record : records)
	{
		String detail = DescribeOpenedDetail(record);

		if (all_workspaces)
		{
			detail = Format("{}@{} {}", record.UserName, record.WorkspaceName, detail);
		}

		if (!record.bLocked && !record.LockWorkspaceName.IsEmpty())
		{
			detail.Append(Format(", locked by {}@{}", record.LockUserName, record.LockWorkspaceName).View());
		}

		lines.PushBack(OutputLine{ActionWord(record.Action), record.StreamPath, detail});
	}

	return lines;
}

Array<OutputLine> DescribePendingChanges(Span<const PendingChangeRecord> changes, uint32 default_opened_count)
{
	Array<OutputLine> lines;

	if (default_opened_count != 0)
	{
		lines.PushBack(OutputLine{String("change"), String("default"), Format("{} file(s)", default_opened_count)});
	}

	for (const PendingChangeRecord& change : changes)
	{
		lines.PushBack(OutputLine{String("change"), FormatPendingChangeId(change.Change), Format("{} file(s) by {}@{} since {} '{}'", change.OpenedCount, change.UserName, change.WorkspaceName, FormatUtcTime(change.CreateTime), FirstLine(change.Description.View()))});
	}

	return lines;
}

Array<OutputLine> DescribeWorkspaceStatus(const WorkspaceScan& scan)
{
	Array<OutputLine> lines = DescribeStatus(scan);

	for (size_t index = 0; index < lines.Size() && index < scan.Files.Size(); ++index)
	{
		const WorkspaceFileStatus& file = scan.Files[index];

		if (file.State != EWorkspaceFileState::Opened || !file.Opened.HasValue())
		{
			continue;
		}

		String detail = Format("for {}", ActionWord(file.Opened->Action));

		if (file.Opened->PendingChange != kDefaultPendingChange)
		{
			detail.Append(Format(" in {}", FormatPendingChangeId(file.Opened->PendingChange)).View());
		}

		if (file.Opened->bLocked)
		{
			detail.Append(", locked");
		}

		if (file.bNeedsResolve)
		{
			detail.Append(", needs resolve");
		}

		if (!file.bDiffersFromBase)
		{
			detail.Append(", unchanged");
		}

		lines[index].Detail = std::move(detail);
	}

	return lines;
}

StringView GetOpenedSyncWord(EOpenedSyncOutcome outcome)
{
	switch (outcome)
	{
	case EOpenedSyncOutcome::Untouched:
		return "skipped";
	case EOpenedSyncOutcome::MovesHave:
		return "opened";
	case EOpenedSyncOutcome::NeedsResolve:
		return "needs-resolve";
	case EOpenedSyncOutcome::DeletedAtTarget:
		return "deleted-opened";
	case EOpenedSyncOutcome::AddedAtTarget:
		return "added-opened";
	}

	return "skipped";
}

StringView GetResolveOutcomeWord(EResolveOutcome outcome)
{
	switch (outcome)
	{
	case EResolveOutcome::Resolved:
		return "resolved";
	case EResolveOutcome::Conflicts:
		return "conflicts";
	case EResolveOutcome::NeedsChoice:
		return "needs-choice";
	case EResolveOutcome::TheirsDeleted:
		return "deleted-at-head";
	case EResolveOutcome::AddedByOther:
		return "added-by-other";
	case EResolveOutcome::ToolFailed:
		return "tool-failed";
	}

	return "unknown";
}

Array<OutputLine> DescribeResolveResult(const ResolveFilesResult& result)
{
	Array<OutputLine> lines;

	for (const ResolvedFile& file : result.Files)
	{
		String detail;

		if (file.Outcome == EResolveOutcome::Resolved)
		{
			detail = Format("{} @{} onto @{}", Lowercase(GetEnum<EResolveType>().NameOf(file.How)), file.BaseChange, file.TheirsChange);

			if (!file.Detail.IsEmpty())
			{
				detail.Append(Format("; {}", file.Detail).View());
			}
		}
		else
		{
			detail = file.Detail;
		}

		if (file.LocalStreamPath != file.StreamPath)
		{
			detail.Append(Format(" (local file {})", file.LocalStreamPath).View());
		}

		lines.PushBack(OutputLine{String(GetResolveOutcomeWord(file.Outcome)), file.StreamPath, std::move(detail)});
	}

	if (result.Files.IsEmpty())
	{
		lines.PushBack(OutputLine{String("resolved"), String("none"), String("no opened file needs resolve")});
	}

	return lines;
}

String FormatAge(uint64 age_seconds)
{
	if (age_seconds < 60)
	{
		return Format("{}s", age_seconds);
	}

	if (age_seconds < 3600)
	{
		return Format("{}m", age_seconds / 60);
	}

	if (age_seconds < 86400)
	{
		return Format("{}h", age_seconds / 3600);
	}

	return Format("{}d", age_seconds / 86400);
}

Array<OutputLine> DescribeShelveResult(const ShelveResult& result)
{
	Array<OutputLine> lines;
	const String change_text = FormatPendingChangeId(result.Change);

	for (const ShelvedFileRecord& file : result.Files)
	{
		String detail = Format("{} in {}", ActionWord(file.Action), change_text);

		if (!IsRemovingAction(file.Action))
		{
			detail.Append(Format(" ({}, {})", file.Type, FormatByteSize(file.Size)).View());
		}

		if (file.Action == EFileAction::MoveAdd && !file.MoveSource.IsEmpty())
		{
			detail.Append(Format(" from {}", file.MoveSource).View());
		}
		else if (file.Action == EFileAction::MoveDelete && !file.MoveTarget.IsEmpty())
		{
			detail.Append(Format(" to {}", file.MoveTarget).View());
		}

		lines.PushBack(OutputLine{String("shelved"), file.StreamPath, std::move(detail)});
	}

	for (const RevertedFile& file : result.Reverted)
	{
		lines.PushBack(OutputLine{String("reverted"), file.StreamPath, Format("was {}", ActionWord(file.Action))});
	}

	String summary = Format(
		"{} file(s), {} on shelf",
		result.TotalShelfFiles,
		FormatByteSize(result.TotalShelfBytes));

	if (result.bCreatedPendingChange)
	{
		summary.Append(" (moved from default)");
	}

	if (result.Upload.ChunksSent > 0)
	{
		summary.Append(Format(", uploaded {} chunk(s)", result.Upload.ChunksSent).View());
	}

	lines.PushBack(OutputLine{String("shelf"), change_text, std::move(summary)});

	return lines;
}

Array<OutputLine> DescribeDeleteShelfResult(PendingChangeId change, const DeleteShelfResult& result)
{
	Array<OutputLine> lines;
	const String change_text = FormatPendingChangeId(change);

	if (!result.bDeleted)
	{
		lines.PushBack(OutputLine{String("skipped"), change_text, String("shelf not found or no matching files")});

		return lines;
	}

	if (result.FilesRemaining == 0)
	{
		lines.PushBack(OutputLine{String("deleted"), change_text, Format("removed shelf ({} file(s))", result.FilesRemoved)});
	}
	else
	{
		lines.PushBack(OutputLine{String("deleted"), change_text, Format("removed {} file(s), {} remaining on shelf", result.FilesRemoved, result.FilesRemaining)});
	}

	return lines;
}

Array<OutputLine> DescribeUnshelveResult(const UnshelveResult& result)
{
	Array<OutputLine> lines;

	for (const UnshelveFileResult& file : result.Files)
	{
		if (file.Outcome == EUnshelveOutcome::Refused)
		{
			String detail;

			if (file.Opened.Refusal == EErrorCode::LockedByOther)
			{
				detail = DescribeRefusal(file.Opened, false);
			}
			else if (!file.ChangesBetween.IsEmpty())
			{
				String changes_text;

				for (size_t index = 0; index < file.ChangesBetween.Size(); ++index)
				{
					if (index > 0)
					{
						changes_text.Append(", ");
					}

					changes_text.Append(Format("{}", file.ChangesBetween[index]).View());
				}

				detail = Format(
					"{} (changes in between {}, use -Force to override)",
					file.RefusalDetail.IsEmpty() ? StringView("newer revisions exist") : file.RefusalDetail.View(),
					changes_text);
			}
			else if (!file.RefusalDetail.IsEmpty())
			{
				detail = file.RefusalDetail;
			}
			else
			{
				detail = DescribeRefusal(file.Opened, false);
			}

			lines.PushBack(OutputLine{String("refused"), file.Opened.StreamPath, std::move(detail)});
			continue;
		}

		String state;

		switch (file.Outcome)
		{
		case EUnshelveOutcome::Opened:
			state = ActionWord(file.Opened.Action);
			break;
		case EUnshelveOutcome::OpenedNeedsResolve:
		case EUnshelveOutcome::ScheduleShelfResolve:
			state = String("needs-resolve");
			break;
		case EUnshelveOutcome::ReplaceLocal:
			state = String("replaced");
			break;
		case EUnshelveOutcome::Refused:
			state = String("refused");
			break;
		}

		String detail = DescribeOpenedDetail(file.Opened);

		if (file.Outcome == EUnshelveOutcome::ScheduleShelfResolve)
		{
			detail.Append(Format(". run `crumb resolve` to merge against {}", FormatPendingChangeId(result.ShelfChange)).View());
		}

		lines.PushBack(OutputLine{std::move(state), file.Opened.StreamPath, std::move(detail)});
	}

	return lines;
}

Array<OutputLine> DescribeShelves(Span<const ShelfRecord> shelves, uint64 now_seconds)
{
	Array<OutputLine> lines;

	for (const ShelfRecord& shelf : shelves)
	{
		const uint64 age = now_seconds >= shelf.Time ? now_seconds - shelf.Time : 0;
		String detail = Format(
			"by {}@{} in {}, age {}, {} file(s), {}",
			shelf.OwnerName,
			shelf.WorkspaceName,
			shelf.Stream,
			FormatAge(age),
			shelf.FileCount,
			FormatByteSize(shelf.TotalBytes));

		const StringView desc = FirstLine(shelf.Description.View());

		if (!desc.IsEmpty())
		{
			detail.Append(Format(" '{}'", desc).View());
		}

		lines.PushBack(OutputLine{String("shelf"), FormatPendingChangeId(shelf.Change), std::move(detail)});
	}

	return lines;
}

Array<OutputLine> DescribeShelfLines(const ShelfDescription& description)
{
	Array<OutputLine> lines;
	const String change_text = FormatPendingChangeId(description.Shelf.Change);
	lines.PushBack(OutputLine{String("shelf"), change_text, Format("updated {} by {}@{} in {}, {} file(s), {}", FormatUtcTime(description.Shelf.Time), description.Shelf.OwnerName, description.Shelf.WorkspaceName, description.Shelf.Stream, description.Shelf.FileCount, FormatByteSize(description.Shelf.TotalBytes))});

	StringView remaining = description.Shelf.Description.View().Trimmed();

	if (!remaining.IsEmpty())
	{
		while (true)
		{
			const size_t newline = remaining.Find('\n');
			StringView part = newline == kInvalidIndex ? remaining : remaining.Substring(0, newline);

			if (part.EndsWith("\r"))
			{
				part = part.Substring(0, part.Size() - 1);
			}

			lines.PushBack(OutputLine{String("description"), change_text, String(part)});

			if (newline == kInvalidIndex)
			{
				break;
			}

			remaining = remaining.Substring(newline + 1);
		}
	}

	for (const ShelvedFileRecord& file : description.Files)
	{
		String detail = Format("{} (base @{}, {})", ActionWord(file.Action), file.BaseChange, file.Type);

		if (!IsRemovingAction(file.Action))
		{
			detail.Append(Format(", {}", FormatByteSize(file.Size)).View());
		}

		if (file.Action == EFileAction::MoveAdd && !file.MoveSource.IsEmpty())
		{
			detail.Append(Format(" from {}", file.MoveSource).View());
		}
		else if (file.Action == EFileAction::MoveDelete && !file.MoveTarget.IsEmpty())
		{
			detail.Append(Format(" to {}", file.MoveTarget).View());
		}

		lines.PushBack(OutputLine{String("shelved"), file.StreamPath, std::move(detail)});
	}

	return lines;
}

Array<OutputLine> DescribeSubmitShelfResult(const SubmitShelfClientResult& result)
{
	Array<OutputLine> lines;

	for (const SubmittedFile& file : result.Files)
	{
		String detail = Format("{}", file.Type);

		if (!IsRemovingAction(file.Action))
		{
			detail.Append(Format(" ({})", FormatByteSize(file.Size)).View());
		}

		lines.PushBack(OutputLine{ActionWord(file.Action), file.StreamPath, std::move(detail)});
	}

	lines.PushBack(OutputLine{String("submitted"), Format("change {}", result.Change), Format("from shelf {}, {} file(s){}", FormatPendingChangeId(result.ShelfChange), result.Files.Size(), result.bAlreadyCommitted ? " (already committed)" : "")});

	return lines;
}

} // namespace CR::Cli

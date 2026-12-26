// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/SyncFiles.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Depot/RevisionSpec.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/ResolveMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kHaveRowsPerBatch = 256;
constexpr size_t kMaxNamedFiles = 20;
constexpr size_t kMassDeleteMinimum = 20;

String NameFiles(Span<const String> paths)
{
	String names;

	for (size_t index = 0; index < std::min(paths.Size(), kMaxNamedFiles); ++index)
	{
		names.Append(Format("\n  {}", paths[index]).View());
	}

	if (paths.Size() > kMaxNamedFiles)
	{
		names.Append(Format("\n  and {} more", paths.Size() - kMaxNamedFiles).View());
	}

	return names;
}

class SyncScope
{
public:
	Result<> Init(const WorkspaceView& view, Span<const String> patterns)
	{
		mpView = &view;

		for (const String& text : patterns)
		{
			CR_TRY_ASSIGN(PathPattern pattern, PathPattern::Parse(text.View()));
			mPatterns.PushBack(std::move(pattern));
		}

		return {};
	}

	bool Contains(StringView stream_path) const
	{
		if (!mpView->Includes(stream_path))
		{
			return false;
		}

		if (mPatterns.IsEmpty())
		{
			return true;
		}

		for (const PathPattern& pattern : mPatterns)
		{
			if (pattern.Matches(stream_path))
			{
				return true;
			}
		}

		return false;
	}

private:
	const WorkspaceView* mpView = nullptr;
	Array<PathPattern> mPatterns;
};

Result<ELocalFileState> ProbeLocal(const Workspace& workspace, const SyncCandidate& candidate)
{
	CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(candidate.StreamPath.View()));

	if (!FileExists(local.View()))
	{
		return ELocalFileState::Missing;
	}

	if (candidate.Have.HasValue())
	{
		const HaveRow& have = *candidate.Have;
		CR_TRY_ASSIGN(const uint64 size, GetFileSize(local.View()));
		CR_TRY_ASSIGN(const int64 write_time, GetWriteTime(local.View()));

		if (size == have.Size && write_time == have.WriteTime)
		{
			return ELocalFileState::SameAsHave;
		}

		Result<StoredFormHash> hashed = HashStoredForm(local.View(), have.Type);

		return hashed && hashed->Id == have.ContentId ? ELocalFileState::SameAsHave : ELocalFileState::DiffersFromHave;
	}

	if (!candidate.Target.HasValue())
	{
		return ELocalFileState::Untracked;
	}

	Result<StoredFormHash> hashed = HashStoredForm(local.View(), candidate.Target->Type);

	return hashed && hashed->Id == candidate.Target->ContentId ? ELocalFileState::UntrackedSameAsTarget : ELocalFileState::Untracked;
}

Array<String> GetViewLines(const WorkspaceView& view)
{
	Array<String> lines;

	for (size_t index = 0; index < view.Lines().Size(); ++index)
	{
		lines.PushBack(view.FormatLine(index));
	}

	return lines;
}

class CandidateSet
{
public:
	SyncCandidate& Add(StringView stream_path)
	{
		const String folded = FoldPathCase(stream_path);
		const uint32 slot = static_cast<uint32>(mCandidates.Size());

		if (!mIndex.Insert(folded, slot))
		{
			return mCandidates[mIndex.At(folded)];
		}

		SyncCandidate& candidate = mCandidates.EmplaceBack();
		candidate.StreamPath = stream_path;

		return candidate;
	}

	bool Contains(StringView folded_path) const
	{
		return mIndex.Contains(folded_path);
	}

	Array<SyncCandidate>& Items()
	{
		return mCandidates;
	}

private:
	HashMap<String, uint32> mIndex;
	Array<SyncCandidate> mCandidates;
};

class HaveWriter
{
public:
	explicit HaveWriter(HaveList& have_list) : mHaveList(have_list) {}

	Result<> Upsert(HaveRow row)
	{
		mBatch.Upserts.PushBack(std::move(row));

		return FlushIfFull();
	}

	Result<> Remove(StringView path)
	{
		mBatch.Removes.PushBack(String(path));

		return FlushIfFull();
	}

	Result<> Flush(
		Optional<ChangeId> base_change = {},
		bool clear_off_base = false,
		Optional<StringView> view_hash = {},
		Optional<StringView> deferred_sync = {})
	{
		mBatch.BaseChange = base_change;
		mBatch.bClearOffBase = clear_off_base;

		if (view_hash.HasValue())
		{
			mBatch.TextSets.PushBack(StateText{String("ViewHash"), String(*view_hash)});
		}

		if (deferred_sync.HasValue())
		{
			if (deferred_sync->IsEmpty())
			{
				mBatch.TextClears.PushBack(String("DeferredSync"));
			}
			else
			{
				mBatch.TextSets.PushBack(StateText{String("DeferredSync"), String(*deferred_sync)});
			}
		}

		if (mBatch.Upserts.IsEmpty() && mBatch.Removes.IsEmpty() && !base_change.HasValue() && !clear_off_base && !view_hash.HasValue() && !deferred_sync.HasValue())
		{
			return {};
		}

		CR_TRY(mHaveList.Apply(mBatch));
		mBatch = HaveListBatch();

		return {};
	}

private:
	Result<> FlushIfFull()
	{
		if (mBatch.Upserts.Size() + mBatch.Removes.Size() >= kHaveRowsPerBatch)
		{
			return Flush();
		}

		return {};
	}

	HaveList& mHaveList;
	HaveListBatch mBatch;
};

Result<HaveRow> MakeHaveRow(const Workspace& workspace, const FileRecord& target, bool off_base)
{
	CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(target.StreamPath.View()));
	HaveRow row;
	row.Path = target.StreamPath;
	row.Change = target.Change;
	row.ContentId = target.ContentId;
	row.Type = target.Type;
	row.StoredSize = target.Size;
	row.bOffBase = off_base;
	CR_TRY_ASSIGN(row.Size, GetFileSize(local.View()));
	CR_TRY_ASSIGN(row.WriteTime, GetWriteTime(local.View()));

	return row;
}

String HashViewLines(Span<const String> view_lines)
{
	ContentHasher hasher;

	for (const String& line : view_lines)
	{
		hasher.Update(ConstByteView(reinterpret_cast<const std::byte*>(line.CStr()), line.Size()));
		const std::byte separator = static_cast<std::byte>('\n');
		hasher.Update(ConstByteView(&separator, 1));
	}

	return hasher.Finish().ToString();
}

Result<> RenameLocalCase(const Workspace& workspace, StringView from, StringView to)
{
	CR_TRY_ASSIGN(const String local_from, workspace.ToLocalPath(from));
	CR_TRY_ASSIGN(const String local_to, workspace.ToLocalPath(to));

	if (!FileExists(local_from.View()))
	{
		return {};
	}

	const String temp = workspace.MakeTempPath();
	CR_TRY(RenameFile(local_from.View(), temp.View(), false));
	const StringView folder = FolderOf(local_to.View());

	if (!folder.IsEmpty())
	{
		Result<> created = CreateFolders(folder);

		if (!created)
		{
			(void)RenameFile(temp.View(), local_from.View(), false);

			return created;
		}
	}

	Result<> renamed = RenameFile(temp.View(), local_to.View(), false);

	if (!renamed)
	{
		(void)RenameFile(temp.View(), local_from.View(), false);

		return renamed;
	}

	return {};
}

String DescribeOpenedOutcome(EOpenedSyncOutcome outcome, const OpenedRow& opened, const Optional<FileRecord>& target)
{
	switch (outcome)
	{
	case EOpenedSyncOutcome::NeedsResolve:
		return Format("opened at base {}, now needs resolve against {}", opened.BaseChange, target.HasValue() ? target->Change : ChangeId(0));
	case EOpenedSyncOutcome::MovesHave:
		return String("opened in a pending change; only its have revision moved");
	case EOpenedSyncOutcome::DeletedAtTarget:
		return String("opened, but deleted at the target change; left as it is, revert it to accept the delete");
	case EOpenedSyncOutcome::AddedAtTarget:
		return String("opened for add, but someone else added this path; revert the add, sync and check the file out");
	case EOpenedSyncOutcome::Untouched:
		break;
	}

	return String("opened in a pending change");
}

ClientResult<Array<String>> RevertDeletedOpened(Connection& connection, Span<const String> paths)
{
	Array<String> closed;

	for (size_t start = 0; start < paths.Size(); start += kMaxPatternsPerRequest)
	{
		RevertFilesRequest request;

		for (size_t index = start; index < std::min(paths.Size(), start + kMaxPatternsPerRequest); ++index)
		{
			request.Patterns.PushBack(paths[index]);
		}

		CR_TRY(connection.RequestStream<RevertFilesResponse>(request, [&](RevertFilesResponse&& frame) -> Result<> {
			for (const OpenedRecord& record : frame.Reverted)
			{
				closed.PushBack(record.StreamPath);
			}

			return {};
		}));
	}

	return closed;
}

ClientResult<> ScheduleResolves(Workspace& workspace, Connection& connection, SyncFilesResult& result)
{
	HaveList& have_list = workspace.GetHaveList();
	CR_TRY_ASSIGN(const Array<OpenedRow> opened_rows, have_list.GetOpened());
	Array<ScheduleResolveEntry> entries;

	for (const OpenedRow& row : opened_rows)
	{
		if (!IsOpenedOnOwnBase(row))
		{
			continue;
		}

		CR_TRY_ASSIGN(const Optional<HaveRow> have, have_list.Find(row.Path.View()));

		if (have.HasValue() && have->Change > row.BaseChange)
		{
			entries.PushBack(ScheduleResolveEntry{row.Path, have->Change});
		}
	}

	for (size_t start = 0; start < entries.Size(); start += kMaxOpenedRecordsPerFrame)
	{
		ScheduleResolveRequest request;

		for (size_t index = start; index < std::min(entries.Size(), start + kMaxOpenedRecordsPerFrame); ++index)
		{
			request.Files.PushBack(entries[index]);
		}

		CR_TRY_ASSIGN(const ScheduleResolveResponse response, connection.Request<ScheduleResolveResponse>(request));
		Array<OpenedRow> upserts;

		for (const OpenedRecord& record : response.Files)
		{
			upserts.PushBack(ToOpenedRow(record));
		}

		CR_TRY(have_list.UpdateOpened(Span<const OpenedRow>(upserts.Data(), upserts.Size()), Span<const String>()));

		for (const ScheduleResolveEntry& entry : request.Files)
		{
			result.Scheduled.PushBack(entry.StreamPath);
		}
	}

	return {};
}

} // namespace

bool IsOpenedOnOwnBase(const OpenedRow& opened)
{
	switch (opened.Action)
	{
	case EFileAction::Edit:
	case EFileAction::Delete:
	case EFileAction::MoveDelete:
		return true;
	case EFileAction::MoveAdd:
		return !opened.MoveSource.IsEmpty() && FoldPathCase(opened.MoveSource.View()) == FoldPathCase(opened.Path.View());
	default:
		return false;
	}
}

EOpenedSyncOutcome PlanOpenedSyncFile(const OpenedSyncCandidate& candidate)
{
	const OpenedRow& opened = candidate.Opened;

	if (!IsOpenedOnOwnBase(opened))
	{
		return candidate.Target.HasValue() ? EOpenedSyncOutcome::AddedAtTarget : EOpenedSyncOutcome::Untouched;
	}

	if (!candidate.Target.HasValue())
	{
		return candidate.Have.HasValue() ? EOpenedSyncOutcome::DeletedAtTarget : EOpenedSyncOutcome::Untouched;
	}

	const FileRecord& target = *candidate.Target;

	if (candidate.Have.HasValue() && candidate.Have->Change == target.Change && candidate.Have->ContentId == target.ContentId && candidate.Have->Type == target.Type)
	{
		return EOpenedSyncOutcome::Untouched;
	}

	return target.Change > opened.BaseChange ? EOpenedSyncOutcome::NeedsResolve : EOpenedSyncOutcome::MovesHave;
}

Result<SyncArguments> ParseSyncArguments(Span<const String> arguments)
{
	SyncArguments parsed;

	for (const String& argument : arguments)
	{
		CR_TRY_ASSIGN(const RevisionSpec spec, RevisionSpec::Parse(argument.View()));

		if (spec.HasRevision())
		{
			if (const RevisionAtChange* at_change = spec.Revision.TryGet<RevisionAtChange>())
			{
				if (parsed.bNone || parsed.TargetRevision.HasValue())
				{
					return CR_MAKE_ERROR("sync cannot mix @change with #none or #revision ('{}')", argument);
				}

				if (parsed.Target.HasValue() && *parsed.Target != at_change->Change)
				{
					return CR_MAKE_ERROR("sync was given two changes, @{} and @{}", *parsed.Target, at_change->Change);
				}

				parsed.Target = at_change->Change;
			}
			else if (const RevisionNumber* number = spec.Revision.TryGet<RevisionNumber>())
			{
				if (parsed.bNone || parsed.Target.HasValue())
				{
					return CR_MAKE_ERROR("sync cannot mix #revision with @change or #none ('{}')", argument);
				}

				if (parsed.TargetRevision.HasValue() && *parsed.TargetRevision != number->Number)
				{
					return CR_MAKE_ERROR("sync was given two revisions, #{} and #{}", *parsed.TargetRevision, number->Number);
				}

				parsed.TargetRevision = number->Number;
			}
			else if (spec.Revision.Is<RevisionNone>())
			{
				if (parsed.Target.HasValue() || parsed.TargetRevision.HasValue())
				{
					return CR_MAKE_ERROR("sync cannot mix #none with another revision ('{}')", argument);
				}

				parsed.bNone = true;
			}
			else if (spec.Revision.Is<RevisionHead>())
			{
				if (parsed.bNone || parsed.Target.HasValue() || parsed.TargetRevision.HasValue())
				{
					return CR_MAKE_ERROR("sync cannot mix #head with another revision ('{}')", argument);
				}
			}
			else
			{
				return CR_MAKE_ERROR("sync takes @change, #revision, #head or #none, not '{}'", argument);
			}
		}

		if (!spec.Path.IsEmpty())
		{
			parsed.Paths.PushBack(spec.Path);
		}
	}

	return parsed;
}

ESyncAction PlanSyncFile(const SyncCandidate& candidate, bool force)
{
	if (candidate.bOpened)
	{
		return ESyncAction::SkipOpened;
	}

	if (!candidate.Target.HasValue())
	{
		if (!candidate.Have.HasValue())
		{
			return ESyncAction::Unchanged;
		}

		if (candidate.Local == ELocalFileState::DiffersFromHave && !force)
		{
			return ESyncAction::Blocked;
		}

		return ESyncAction::Delete;
	}

	const FileRecord& target = *candidate.Target;

	if (candidate.Have.HasValue())
	{
		const HaveRow& have = *candidate.Have;

		switch (candidate.Local)
		{
		case ELocalFileState::Missing:
			return ESyncAction::Update;
		case ELocalFileState::DiffersFromHave:
			return force ? ESyncAction::Update : ESyncAction::Blocked;
		default:
			break;
		}

		if (have.ContentId != target.ContentId || force)
		{
			return ESyncAction::Update;
		}

		if (have.Change != target.Change || have.Type != target.Type)
		{
			return ESyncAction::Refresh;
		}

		return ESyncAction::Unchanged;
	}

	switch (candidate.Local)
	{
	case ELocalFileState::Missing:
		return ESyncAction::Add;
	case ELocalFileState::UntrackedSameAsTarget:
		return ESyncAction::Refresh;
	default:
		return force ? ESyncAction::Add : ESyncAction::Blocked;
	}
}

bool IsMassDelete(size_t deletes, uint64 have_count)
{
	return deletes >= kMassDeleteMinimum && static_cast<uint64>(deletes) * 4 >= have_count;
}

ClientResult<SyncFilesResult> SyncFiles(
	Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	const SyncOptions& options)
{
	const WorkspaceConfig& config = workspace.GetConfig();
	HaveList& have_list = workspace.GetHaveList();
	Array<String> patterns;

	if (!options.Paths.IsEmpty())
	{
		CR_TRY_ASSIGN(patterns, ResolvePathPatterns(workspace, options.Paths, options.CurrentFolder));
	}

	SyncScope scope;
	CR_TRY(scope.Init(config.View, Span<const String>(patterns.Data(), patterns.Size())));
	const Array<String> view_lines = GetViewLines(config.View);
	CR_TRY_ASSIGN(const ChangeId base_change, have_list.GetBaseChange());
	const ChangeId requested = options.Target.HasValue() ? *options.Target : kHeadChange;

	const String view_hash = HashViewLines(view_lines);
	CR_TRY_ASSIGN(const Optional<String> stored_view_hash, have_list.GetText("ViewHash"));
	const bool view_changed = stored_view_hash.HasValue() && *stored_view_hash != view_hash;
	const bool need_full_have =
		options.bNone || (!options.TargetRevision.HasValue() && (base_change == ChangeId(0) || options.bForce || view_changed));

	HashMap<String, HaveRow> have_rows;
	uint64 have_count = 0;

	if (need_full_have)
	{
		CR_TRY(have_list.ForEach([&](const HaveRow& row) -> Result<> {
			++have_count;

			if (scope.Contains(row.Path.View()))
			{
				have_rows.Insert(row.FoldedPath, row);
			}

			return {};
		}));
	}
	else
	{
		CR_TRY_ASSIGN(have_count, have_list.Count());
	}

	HashMap<String, OpenedRow> opened;
	CR_TRY_ASSIGN(const Array<OpenedRow> opened_rows, have_list.GetOpened());

	for (const OpenedRow& row : opened_rows)
	{
		opened.Insert(FoldPathCase(row.Path.View()), row);
	}

	SyncFilesResult result;
	result.bPreview = options.bPreview;
	CandidateSet candidates;

	auto list_files = [&](Array<String> list_patterns, auto&& on_record) -> ClientResult<> {
		ListFilesRequest request;
		request.Stream = config.Stream;
		request.Change = requested == kHeadChange && result.Target != ChangeId(0) ? result.Target : requested;
		request.View = view_lines;
		request.Patterns = std::move(list_patterns);
		CR_TRY(connection.RequestStream<ListFilesResponse>(request, [&](ListFilesResponse&& frame) -> Result<> {
			result.Target = frame.Change;

			for (FileRecord& record : frame.Files)
			{
				on_record(std::move(record));
			}

			return {};
		}));

		return {};
	};

	if (options.bNone)
	{
		result.Target = ChangeId(0);

		for (const auto& entry : have_rows)
		{
			candidates.Add(entry.Value.Path.View());
		}
	}
	else if (options.TargetRevision.HasValue())
	{
		if (patterns.IsEmpty())
		{
			return RemoteError(Error(String("Syncing to a file revision #N requires naming the file(s)")));
		}

		for (size_t start = 0; start < patterns.Size(); start += kMaxRevisionQueriesPerRequest)
		{
			const size_t end = std::min(patterns.Size(), start + kMaxRevisionQueriesPerRequest);
			ResolveRevisionsRequest request;
			request.Stream = config.Stream;

			for (size_t index = start; index < end; ++index)
			{
				RevisionQuery& query = request.Queries.EmplaceBack();
				query.StreamPath = patterns[index];
				query.Number = *options.TargetRevision;
			}

			CR_TRY_ASSIGN(const ResolveRevisionsResponse response, connection.Request<ResolveRevisionsResponse>(request));

			for (const FileRecord& record : response.Files)
			{
				SyncCandidate& candidate = candidates.Add(record.StreamPath.View());

				if (record.Change != ChangeId(0) && !IsRemovingAction(record.Action))
				{
					candidate.Target = record;

					if (record.Change > result.Target)
					{
						result.Target = record.Change;
					}
				}
			}
		}
	}
	else if (base_change == ChangeId(0) || options.bForce || view_changed)
	{
		CR_TRY(list_files(patterns, [&](FileRecord&& record) {
			SyncCandidate& candidate = candidates.Add(record.StreamPath.View());
			candidate.Target = std::move(record);
		}));

		for (const auto& entry : have_rows)
		{
			if (!candidates.Contains(entry.Key.View()))
			{
				candidates.Add(entry.Value.Path.View());
			}
		}

		for (const OpenedRow& row : opened_rows)
		{
			if (scope.Contains(row.Path.View()))
			{
				const String folded = FoldPathCase(row.Path.View());

				if (!candidates.Contains(folded.View()))
				{
					candidates.Add(row.Path.View());
				}
			}
		}
	}
	else
	{
		ListChangedFilesRequest request;
		request.Stream = config.Stream;
		request.FromChange = base_change;
		request.ToChange = requested;
		request.View = view_lines;
		request.Patterns = patterns;
		CR_TRY(connection.RequestStream<ListChangedFilesResponse>(request, [&](ListChangedFilesResponse&& frame) -> Result<> {
			result.Target = frame.ToChange;

			for (FileRecord& record : frame.Files)
			{
				SyncCandidate& candidate = candidates.Add(record.StreamPath.View());

				if (!IsRemovingAction(record.Action))
				{
					candidate.Target = std::move(record);
				}
			}

			return {};
		}));

		struct OffBasePath
		{
			String Folded;
			String Path;
		};

		Array<OffBasePath> off_base;

		CR_TRY(have_list.ForEachOffBaseOrAfter(base_change, [&](const HaveRow& row) -> Result<> {
			if (scope.Contains(row.Path.View()))
			{
				have_rows.Insert(row.FoldedPath, row);

				if (!candidates.Contains(row.FoldedPath.View()))
				{
					off_base.PushBack(OffBasePath{row.FoldedPath, row.Path});
				}
			}

			return {};
		}));

		for (const OpenedRow& row : opened_rows)
		{
			if (scope.Contains(row.Path.View()))
			{
				String folded = FoldPathCase(row.Path.View());

				if (!candidates.Contains(folded.View()))
				{
					off_base.PushBack(OffBasePath{std::move(folded), row.Path});
				}
			}
		}

		CR_TRY_ASSIGN(const Optional<String> deferred, have_list.GetText("DeferredSync"));

		if (deferred.HasValue() && !deferred->IsEmpty())
		{
			StringView remaining = deferred->View();

			while (!remaining.IsEmpty())
			{
				const size_t nl = remaining.Find('\n');
				const StringView path = nl == kInvalidIndex ? remaining : remaining.Substring(0, nl);
				remaining = nl == kInvalidIndex ? StringView() : remaining.Substring(nl + 1);

				if (!path.IsEmpty() && scope.Contains(path))
				{
					String folded = FoldPathCase(path);

					if (!candidates.Contains(folded.View()))
					{
						off_base.PushBack(OffBasePath{std::move(folded), String(path)});
					}
				}
			}
		}

		std::sort(off_base.begin(), off_base.end(), [](const OffBasePath& left, const OffBasePath& right) {
			return left.Folded.View() < right.Folded.View();
		});

		size_t unique_count = 0;

		for (size_t index = 0; index < off_base.Size(); ++index)
		{
			if (unique_count == 0 || off_base[index].Folded.View() != off_base[unique_count - 1].Folded.View())
			{
				if (unique_count != index)
				{
					off_base[unique_count] = std::move(off_base[index]);
				}

				++unique_count;
			}
		}

		off_base.Resize(unique_count);

		for (size_t start = 0; start < off_base.Size(); start += kMaxPatternsPerRequest)
		{
			Array<String> group;

			for (size_t index = start; index < std::min(off_base.Size(), start + kMaxPatternsPerRequest); ++index)
			{
				group.PushBack(off_base[index].Path);
				candidates.Add(off_base[index].Path.View());
			}

			CR_TRY(list_files(std::move(group), [&](FileRecord&& record) {
				SyncCandidate& candidate = candidates.Add(record.StreamPath.View());
				candidate.Target = std::move(record);
			}));
		}
	}

	Array<DownloadFile> downloads;
	Array<size_t> download_actions;
	Array<String> blocked;
	Array<String> case_renames;
	Array<String> revert_deleted;

	for (SyncCandidate& candidate : candidates.Items())
	{
		const String folded = FoldPathCase(candidate.StreamPath.View());

		if (const auto found = have_rows.Find(folded); found != have_rows.end())
		{
			candidate.Have = found->Value;
		}
		else if (!need_full_have)
		{
			CR_TRY_ASSIGN(candidate.Have, have_list.Find(candidate.StreamPath.View()));

			if (candidate.Have.HasValue())
			{
				have_rows.Insert(folded, *candidate.Have);
			}
		}

		const auto opened_row = opened.Find(folded);
		candidate.bOpened = opened_row != opened.end();
		EOpenedSyncOutcome opened_outcome = EOpenedSyncOutcome::Untouched;
		bool accept_deleted = false;

		if (candidate.bOpened)
		{
			OpenedSyncCandidate opened_candidate;
			opened_candidate.Opened = opened_row->Value;
			opened_candidate.Target = candidate.Target;
			opened_candidate.Have = candidate.Have;
			opened_outcome = PlanOpenedSyncFile(opened_candidate);

			if (opened_row->Value.Action == EFileAction::Delete && !candidate.Target.HasValue() && result.Target >= opened_row->Value.BaseChange)
			{
				accept_deleted = true;
				opened_outcome = EOpenedSyncOutcome::DeletedAtTarget;
				revert_deleted.PushBack(opened_row->Value.Path);
			}
			else if (opened_outcome == EOpenedSyncOutcome::Untouched)
			{
				continue;
			}
		}
		else
		{
			CR_TRY_ASSIGN(candidate.Local, ProbeLocal(workspace, candidate));
		}

		const ESyncAction action = accept_deleted ? ESyncAction::Delete : PlanSyncFile(candidate, options.bForce);

		if (action == ESyncAction::Unchanged)
		{
			continue;
		}

		SyncFileAction& file = result.Files.EmplaceBack();
		file.StreamPath = candidate.StreamPath;
		file.Action = action;
		file.Target = candidate.Target;
		file.Opened = opened_outcome;

		if ((action == ESyncAction::Refresh || action == ESyncAction::Update) && candidate.Have.HasValue() && candidate.Target.HasValue() && candidate.Have->Path.View() != candidate.Target->StreamPath.View())
		{
			case_renames.PushBack(candidate.Have->Path);
			case_renames.PushBack(candidate.Target->StreamPath);
		}

		if (accept_deleted)
		{
			file.Reason = String("already deleted at the target change");
		}
		else if (action == ESyncAction::SkipOpened)
		{
			file.Reason = DescribeOpenedOutcome(opened_outcome, opened_row->Value, candidate.Target);
		}
		else if (action == ESyncAction::Blocked)
		{
			file.Reason = candidate.Have.HasValue() ? String("changed locally without checkout (hijacked)") : String("an untracked file is in the way");
			blocked.PushBack(candidate.StreamPath);
		}
	}

	if (result.Files.Size() > 1)
	{
		Array<String> folded_files;
		folded_files.Reserve(result.Files.Size());
		Array<size_t> order;
		order.Resize(result.Files.Size());

		for (size_t index = 0; index < result.Files.Size(); ++index)
		{
			folded_files.PushBack(FoldPathCase(result.Files[index].StreamPath.View()));
			order[index] = index;
		}

		std::sort(order.begin(), order.end(), [&](size_t left, size_t right) {
			return folded_files[left].View() < folded_files[right].View();
		});

		Array<SyncFileAction> sorted;
		sorted.Reserve(result.Files.Size());

		for (const size_t index : order)
		{
			sorted.PushBack(std::move(result.Files[index]));
		}

		result.Files = std::move(sorted);
	}

	if (options.bPreview)
	{
		return result;
	}

	Array<String> deletes;

	for (const SyncFileAction& file : result.Files)
	{
		if (file.Action == ESyncAction::Delete && file.Opened != EOpenedSyncOutcome::DeletedAtTarget)
		{
			deletes.PushBack(file.StreamPath);
		}
	}

	if (!options.bAllowMassDelete && !options.bNone && IsMassDelete(deletes.Size(), have_count))
	{
		return RemoteError(CR_MAKE_ERROR(
			"Sync stopped: it would delete {} of the {} files in the workspace, and nothing was changed. Files go missing "
			"like this when they were deleted from the stream, and also when the server stops letting you read them. "
			"Use -AllowMassDelete to delete them:{}",
			deletes.Size(),
			have_count,
			NameFiles(Span<const String>(deletes.Data(), deletes.Size()))));
	}

	if (!blocked.IsEmpty())
	{
		return RemoteError(CR_MAKE_ERROR(
			"Sync stopped: {} file(s) changed locally without checkout or are in the way, and nothing was changed. Use -Force to replace them:{}",
			blocked.Size(),
			NameFiles(Span<const String>(blocked.Data(), blocked.Size()))));
	}

	if (!revert_deleted.IsEmpty())
	{
		CR_TRY(RevertDeletedOpened(connection, Span<const String>(revert_deleted.Data(), revert_deleted.Size())));
		CR_TRY(have_list.UpdateOpened(Span<const OpenedRow>(), Span<const String>(revert_deleted.Data(), revert_deleted.Size())));
	}

	const bool off_base_sync = !options.Paths.IsEmpty() || options.bNone || options.TargetRevision.HasValue();
	String deferred_paths;
	HaveWriter writer(have_list);

	if (!options.bKeepLocal)
	{
		for (size_t index = 0; index + 1 < case_renames.Size(); index += 2)
		{
			CR_TRY(RenameLocalCase(workspace, case_renames[index].View(), case_renames[index + 1].View()));
		}
	}

	Result<> local_phase = [&]() -> Result<> {
		for (const SyncFileAction& file : result.Files)
		{
			if (file.Action == ESyncAction::Delete)
			{
				if (!options.bKeepLocal)
				{
					const auto found_have = have_rows.Find(FoldPathCase(file.StreamPath.View()));
					const StringView local_stream =
						found_have != have_rows.end() ? found_have->Value.Path.View() : file.StreamPath.View();
					CR_TRY(RemoveWorkspaceFile(workspace, local_stream));
				}

				CR_TRY(writer.Remove(file.StreamPath.View()));
			}
		}

		for (size_t index = 0; index < result.Files.Size(); ++index)
		{
			const SyncFileAction& file = result.Files[index];

			if (file.Action == ESyncAction::SkipOpened && (file.Opened == EOpenedSyncOutcome::AddedAtTarget || file.Opened == EOpenedSyncOutcome::DeletedAtTarget))
			{
				if (!deferred_paths.IsEmpty())
				{
					deferred_paths.PushBack('\n');
				}

				deferred_paths.Append(file.StreamPath.View());
			}
			else if (file.Action == ESyncAction::SkipOpened && (file.Opened == EOpenedSyncOutcome::MovesHave || file.Opened == EOpenedSyncOutcome::NeedsResolve))
			{
				HaveRow row;
				row.Path = file.Target->StreamPath;
				row.Change = file.Target->Change;
				row.ContentId = file.Target->ContentId;
				row.Type = file.Target->Type;
				row.Size = file.Target->Size;
				row.StoredSize = file.Target->Size;
				row.WriteTime = 0;
				row.bOffBase = off_base_sync;
				CR_TRY(writer.Upsert(std::move(row)));
			}
			else if (file.Action == ESyncAction::Refresh)
			{
				if (!options.bKeepLocal)
				{
					CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(file.StreamPath.View()));
					CR_TRY(SetFileExecutable(local.View(), file.Target->Type.HasFlag(EFileTypeFlags::Executable)));
					CR_TRY(MakeReadOnly(workspace, file.StreamPath.View(), file.Target->Type));
					CR_TRY_ASSIGN(HaveRow row, MakeHaveRow(workspace, *file.Target, off_base_sync));
					CR_TRY(writer.Upsert(std::move(row)));
				}
				else
				{
					HaveRow row;
					row.Path = file.Target->StreamPath;
					row.Change = file.Target->Change;
					row.ContentId = file.Target->ContentId;
					row.Type = file.Target->Type;
					row.Size = file.Target->Size;
					row.StoredSize = file.Target->Size;
					row.WriteTime = 0;
					row.bOffBase = off_base_sync;
					CR_TRY(writer.Upsert(std::move(row)));
				}
			}
			else if (file.Action == ESyncAction::Add || file.Action == ESyncAction::Update)
			{
				if (options.bKeepLocal)
				{
					HaveRow row;
					row.Path = file.Target->StreamPath;
					row.Change = file.Target->Change;
					row.ContentId = file.Target->ContentId;
					row.Type = file.Target->Type;
					row.Size = file.Target->Size;
					row.StoredSize = file.Target->Size;
					row.WriteTime = 0;
					row.bOffBase = off_base_sync;
					CR_TRY_ASSIGN(const String local, workspace.ToLocalPath(file.Target->StreamPath.View()));

					if (FileExists(local.View()))
					{
						if (Result<uint64> size = GetFileSize(local.View()); size)
						{
							row.Size = *size;
						}

						if (Result<int64> mtime = GetWriteTime(local.View()); mtime)
						{
							row.WriteTime = *mtime;
						}
					}

					CR_TRY(writer.Upsert(std::move(row)));
				}
				else
				{
					DownloadFile& download = downloads.EmplaceBack();
					download.StreamPath = file.Target->StreamPath;
					download.ContentId = file.Target->ContentId;
					download.Size = file.Target->Size;
					download.Type = file.Target->Type;
					download_actions.PushBack(index);
				}
			}
		}

		return {};
	}();

	if (!local_phase)
	{
		(void)writer.Flush();

		return RemoteError(std::move(local_phase.error()));
	}

	CR_TRY(writer.Flush());

	if (!downloads.IsEmpty())
	{
		ChunkCache own_cache;

		if (cache == nullptr)
		{
			CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), config.CacheMaxSize));
			cache = &own_cache;
		}

		size_t files_placed = 0;
		ClientResult<DownloadStats> downloaded =
			DownloadFiles(
				workspace,
				connection,
				cache,
				Span<const DownloadFile>(downloads.Data(), downloads.Size()),
				[&](size_t download_index, const PlacedFile& placed) -> Result<> {
					const FileRecord& target = *result.Files[download_actions[download_index]].Target;
					HaveRow row;
					row.Path = target.StreamPath;
					row.Change = target.Change;
					row.ContentId = target.ContentId;
					row.Type = target.Type;
					row.Size = placed.Size;
					row.StoredSize = target.Size;
					row.WriteTime = placed.WriteTime;
					row.bOffBase = off_base_sync;
					CR_TRY(writer.Upsert(std::move(row)));
					++files_placed;

					if (options.OnFilePlaced)
					{
						return options.OnFilePlaced(files_placed, downloads.Size());
					}

					return {};
				},
				options.Transfer);

		if (!downloaded)
		{
			(void)writer.Flush();

			return std::unexpected(std::move(downloaded.error()));
		}

		result.Download = *downloaded;
	}

	if (options.Paths.IsEmpty() && !options.bNone && !options.TargetRevision.HasValue())
	{
		CR_TRY(writer.Flush(result.Target, true, view_hash.View(), deferred_paths.View()));
		result.bMovedBaseChange = true;
	}
	else
	{
		CR_TRY(writer.Flush());
	}

	ClientResult<> scheduled = ScheduleResolves(workspace, connection, result);

	if (!scheduled)
	{
		result.ScheduleError = scheduled.error().Message();
	}

	return result;
}

} // namespace CR

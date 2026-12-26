// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotContentRows.hpp>
#include <Crumb/Server/Depot/DepotOpenedRows.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

namespace {

constexpr size_t kMaxDescriptionSize = 64 * 1024;

enum class ESubmitStage : uint8
{
	Begin,
	Commit,
};

constexpr EErrorCode GetAddOfLiveFileCode(ESubmitStage stage)
{
	(void)stage;

	return EErrorCode::AlreadyExists;
}

struct SubmitTarget
{
	String Folded;
	bool bHasFile = false;
	FileId File = {};
	ChangeId Head = {};
	uint32 HeadNumber = 0;
	bool bLive = false;
	bool bCaseOnlyMove = false;
	size_t SourceIndex = kInvalidIndex;
	ChangeId SourceBase = {};
	FileType OpenedType;
};

struct SubmitCheck
{
	StreamId Stream = {};
	String WorkspaceName;
	Array<SubmitTarget> Targets;
};

bool HasContent(EFileAction action)
{
	return !IsRemovingAction(action);
}

bool CarriesSourceContent(const DepotSubmitFile& file)
{
	return file.Action == EFileAction::MoveAdd && file.Content.IsZero() && file.Size == 0 && file.Chunks.IsEmpty();
}

DepotResult<> CheckDescription(StringView description)
{
	if (description.Trimmed().IsEmpty() || description.Size() > kMaxDescriptionSize)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A change needs a description of 1 to {} bytes", kMaxDescriptionSize);
	}

	return {};
}

DepotResult<Array<String>> CheckPlanFiles(Span<const DepotSubmitFile> files, bool with_chunks)
{
	if (files.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A submit needs at least one file");
	}

	Array<String> folded_paths;
	folded_paths.Reserve(files.Size());
	HashSet<String> seen;

	for (const DepotSubmitFile& file : files)
	{
		CR_TRY_ASSIGN(String folded, ValidateAndFoldPath(file.Path.View()));
		CR_TRY(ValidateFileType(file.Type));

		if (!seen.Insert(folded))
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The submit names {} twice", file.Path);
		}

		if (file.Action == EFileAction::Branch || file.Action == EFileAction::Integrate)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Submitting {} with action {} is not supported", file.Path, file.Action);
		}

		if ((file.Action == EFileAction::MoveAdd) == file.MoveSource.IsEmpty())
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "{} has action {}, and only a MoveAdd has a move source, which it must", file.Path, file.Action);
		}

		if (file.Action == EFileAction::MoveAdd)
		{
			CR_TRY(ValidateAndFoldPath(file.MoveSource.View()));
		}

		const bool removes = !HasContent(file.Action);

		if (with_chunks && CarriesSourceContent(file))
		{
			folded_paths.PushBack(std::move(folded));

			continue;
		}

		if (removes != file.Content.IsZero() || (removes && file.Size != 0) || (removes && !file.Chunks.IsEmpty()))
		{
			return CR_MAKE_DEPOT_ERROR(
				InvalidArgument,
				"{} has action {} and a content that doesn't fit it",
				file.Path,
				file.Action);
		}

		if (with_chunks && !removes)
		{
			ChunkedContentView content;
			content.Id = file.Content;
			content.Size = file.Size;
			content.Chunks = Span<const ContentChunk>(file.Chunks.Data(), file.Chunks.Size());
			CR_TRY(ValidateChunkedContent(content));
		}

		folded_paths.PushBack(std::move(folded));
	}

	return folded_paths;
}

struct SubmitRefusals
{
	Array<String> NotOpened;
	Array<String> WrongAction;
	Array<String> HalfMove;
	Array<String> OutOfDate;
	Array<String> NeedsResolve;
	Array<String> AlreadyExists;
	Array<DepotLockHolder> Locked;

	void Add(EErrorCode code, StringView path)
	{
		Array<String>& list = code == EErrorCode::OutOfDate      ? OutOfDate
		                      : code == EErrorCode::NeedsResolve ? NeedsResolve
		                                                         : AlreadyExists;
		list.EmplaceBack(path);
	}
};

Optional<DepotError> MakeGroupError(EErrorCode code, Array<String>& paths, StringView why)
{
	if (paths.IsEmpty())
	{
		return {};
	}

	DepotError error(code, Format("{} of the files {}, {} first", paths.Size(), why, paths[0]));

	return Optional<DepotError>(std::move(error).WithPaths(std::move(paths)));
}

DepotResult<SubmitCheck> CheckSubmit(
	Database& database,
	WorkspaceId workspace_id,
	UserId user,
	PendingChangeId change,
	Span<const DepotSubmitFile> files,
	Span<const String> folded_paths,
	ESubmitStage stage)
{
	CR_TRY_ASSIGN(const DepotWorkspace workspace, ReadOwnedWorkspace(database, workspace_id, user));
	CR_TRY(CheckStreamOpen(database, workspace.Settings.Stream));

	CR_TRY(CheckPendingChange(database, workspace_id, change));

	CR_TRY_ASSIGN(
		Statement find_opened,
		database.Prepare("SELECT PendingChange, Action, BaseChange, NeedsResolve, MoveSource, MoveTarget, "
		                 "TypeBase, TypeFlags, KeepHead FROM Opened "
		                 "WHERE Workspace = ?1 AND FoldedPath = ?2"));
	CR_TRY_ASSIGN(
		Statement find_file,
		database.Prepare("SELECT f.Id, f.HeadChange, r.Number, f.HeadAction FROM Files f "
		                 "JOIN Revisions r ON r.File = f.Id AND r.Change = f.HeadChange "
		                 "WHERE f.Stream = ?1 AND f.FoldedPath = ?2"));
	CR_TRY_ASSIGN(
		Statement find_live_below,
		database.Prepare("SELECT FoldedPath FROM Files WHERE Stream = ?1 AND FoldedPath >= ?2 AND FoldedPath < ?3 "
		                 "AND HeadAction NOT IN (?4, ?5)"));
	CR_TRY_ASSIGN(
		Statement find_lock,
		database.Prepare("SELECT l.Workspace, l.Time, w.Name, w.Owner, u.Name FROM Locks l "
		                 "JOIN Workspaces w ON w.Id = l.Workspace JOIN Users u ON u.Id = w.Owner WHERE l.File = ?1"));

	SubmitCheck check;
	check.Stream = workspace.Settings.Stream;
	check.WorkspaceName = workspace.Settings.Name;
	check.Targets.Reserve(files.Size());
	SubmitRefusals refusals;
	HashMap<String, size_t> plan_index;
	Array<String> move_partners(files.Size());
	Array<bool> needs_resolve(files.Size());
	Array<ChangeId> opened_bases(files.Size());
	bool has_moves = false;

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotSubmitFile& file = files[index];
		SubmitTarget& target = check.Targets.EmplaceBack();
		target.Folded = folded_paths[index];
		needs_resolve[index] = false;

		find_opened.Reset();
		CR_TRY(find_opened.BindAll(workspace_id, target.Folded.View()));
		CR_TRY_ASSIGN(const bool is_opened, find_opened.Step());

		if (!is_opened || find_opened.GetId<PendingChangeId>(0) != change)
		{
			refusals.NotOpened.PushBack(file.Path);
			find_opened.Reset();

			continue;
		}

		const EFileAction opened_action = static_cast<EFileAction>(find_opened.GetInt64(1));
		opened_bases[index] = find_opened.GetId<ChangeId>(2);
		needs_resolve[index] = find_opened.GetInt64(3) != 0;
		const String opened_source(find_opened.IsColumnNull(4) ? StringView() : find_opened.GetText(4));
		const String opened_target(find_opened.IsColumnNull(5) ? StringView() : find_opened.GetText(5));
		target.OpenedType = ReadFileType(find_opened, 6);
		find_opened.Reset();

		if (opened_action != file.Action ||
		    FoldPathCase(opened_source.View()) != FoldPathCase(file.MoveSource.View()))
		{
			refusals.WrongAction.PushBack(file.Path);

			continue;
		}

		if (file.Action == EFileAction::MoveAdd)
		{
			has_moves = true;
			move_partners[index] = FoldPathCase(opened_source.View());
			target.bCaseOnlyMove = move_partners[index] == target.Folded;
		}
		else if (file.Action == EFileAction::MoveDelete)
		{
			has_moves = true;
			move_partners[index] = FoldPathCase(opened_target.View());
		}

		plan_index.Insert(target.Folded, index);
		find_file.Reset();
		CR_TRY(find_file.BindAll(check.Stream, target.Folded.View()));
		CR_TRY_ASSIGN(const bool has_file, find_file.Step());

		if (has_file)
		{
			target.bHasFile = true;
			target.File = find_file.GetId<FileId>(0);
			target.Head = find_file.GetId<ChangeId>(1);
			target.HeadNumber = static_cast<uint32>(find_file.GetInt64(2));
			target.bLive = !IsRemovingAction(static_cast<EFileAction>(find_file.GetInt64(3)));
		}

		find_file.Reset();

		if (target.bHasFile)
		{
			find_lock.Reset();
			CR_TRY(find_lock.BindId(1, target.File));
			CR_TRY_ASSIGN(const bool locked, find_lock.Step());

			if (locked && find_lock.GetId<WorkspaceId>(0) != workspace_id)
			{
				DepotLockHolder& holder = refusals.Locked.EmplaceBack();
				holder.Path = file.Path;
				holder.Workspace = find_lock.GetId<WorkspaceId>(0);
				holder.Since = find_lock.GetUInt64(1);
				holder.WorkspaceName = find_lock.GetText(2);
				holder.User = find_lock.GetId<UserId>(3);
				holder.UserName = find_lock.GetText(4);
			}

			find_lock.Reset();
		}
	}

	if (has_moves)
	{
		for (size_t index = 0; index < files.Size(); ++index)
		{
			const EFileAction action = files[index].Action;

			if ((action != EFileAction::MoveAdd && action != EFileAction::MoveDelete) || check.Targets[index].bCaseOnlyMove || move_partners[index].IsEmpty())
			{
				continue;
			}

			auto found = plan_index.Find(move_partners[index]);
			const EFileAction partner_action = action == EFileAction::MoveAdd ? EFileAction::MoveDelete : EFileAction::MoveAdd;

			if (found == plan_index.end() || files[found->Value].Action != partner_action)
			{
				refusals.HalfMove.PushBack(files[index].Path);

				continue;
			}

			if (action == EFileAction::MoveAdd)
			{
				check.Targets[index].SourceIndex = found->Value;
			}
		}
	}

	HashSet<String> removing_paths;
	HashSet<String> new_paths;

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotSubmitFile& file = files[index];
		const SubmitTarget& target = check.Targets[index];

		if (!plan_index.Contains(target.Folded))
		{
			continue;
		}

		if (IsRemovingAction(file.Action))
		{
			removing_paths.Insert(target.Folded);
		}
		else if (file.Action == EFileAction::Add || (file.Action == EFileAction::MoveAdd && !target.bCaseOnlyMove))
		{
			new_paths.Insert(target.Folded);
		}
	}

	HashSet<String> free_ancestors;

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotSubmitFile& file = files[index];
		SubmitTarget& target = check.Targets[index];

		if (!plan_index.Contains(target.Folded))
		{
			continue;
		}

		const ChangeId opened_base = opened_bases[index];
		const bool new_path = file.Action == EFileAction::Add || (file.Action == EFileAction::MoveAdd && !target.bCaseOnlyMove);

		if (file.Action == EFileAction::MoveAdd)
		{
			target.SourceBase = target.bCaseOnlyMove                  ? opened_base
			                    : target.SourceIndex != kInvalidIndex ? opened_bases[target.SourceIndex]
			                                                          : ChangeId{};
		}

		if (new_path)
		{
			if (target.bLive)
			{
				refusals.Add(GetAddOfLiveFileCode(stage), file.Path.View());
			}
			else if (opened_base != file.BaseChange || target.Head != file.BaseChange)
			{
				refusals.Add(EErrorCode::OutOfDate, file.Path.View());
			}
			else
			{
				bool path_conflict = false;

				for (size_t slash = target.Folded.View().Find('/'); slash != kInvalidIndex; slash = target.Folded.View().Find('/', slash + 1))
				{
					const String ancestor(target.Folded.View().Substring(0, slash));

					if (new_paths.Contains(ancestor))
					{
						path_conflict = true;
						break;
					}

					if (removing_paths.Contains(ancestor) || free_ancestors.Contains(ancestor))
					{
						continue;
					}

					find_file.Reset();
					CR_TRY(find_file.BindAll(check.Stream, ancestor.View()));
					CR_TRY_ASSIGN(const bool has_ancestor, find_file.Step());
					const bool ancestor_live = has_ancestor && !IsRemovingAction(static_cast<EFileAction>(find_file.GetInt64(3)));
					find_file.Reset();

					if (ancestor_live)
					{
						path_conflict = true;
						break;
					}

					free_ancestors.Insert(ancestor);
				}

				if (!path_conflict)
				{
					const String low = Format("{}/", target.Folded);
					const String high = Format("{}0", target.Folded);
					find_live_below.Reset();
					CR_TRY(find_live_below.BindAll(
						check.Stream,
						low.View(),
						high.View(),
						static_cast<int64>(EFileAction::Delete),
						static_cast<int64>(EFileAction::MoveDelete)));

					while (true)
					{
						CR_TRY_ASSIGN(const bool has_child, find_live_below.Step());

						if (!has_child)
						{
							break;
						}

						if (!removing_paths.Contains(String(find_live_below.GetText(0))))
						{
							path_conflict = true;
							break;
						}
					}

					find_live_below.Reset();
				}

				if (path_conflict)
				{
					refusals.Add(GetAddOfLiveFileCode(stage), file.Path.View());
				}
			}

			continue;
		}

		if (needs_resolve[index])
		{
			refusals.Add(EErrorCode::NeedsResolve, file.Path.View());
		}
		else if (!target.bLive || target.Head != opened_base || opened_base != file.BaseChange)
		{
			refusals.Add(EErrorCode::OutOfDate, file.Path.View());
		}
	}

	if (Optional<DepotError> error = MakeGroupError(EErrorCode::NotOpened, refusals.NotOpened, Format("are not opened in pending change {}", change).View()); error.HasValue())
	{
		return std::move(*error);
	}

	if (!refusals.Locked.IsEmpty())
	{
		Array<String> paths;

		for (const DepotLockHolder& holder : refusals.Locked)
		{
			paths.PushBack(holder.Path);
		}

		return DepotError(EErrorCode::LockedByOther, Format("{} of the files are locked by other workspaces: {}", paths.Size(), DescribeLockHolder(refusals.Locked[0])))
		    .WithPaths(std::move(paths))
		    .WithLockHolders(std::move(refusals.Locked));
	}

	if (Optional<DepotError> error = MakeGroupError(EErrorCode::AlreadyExists, refusals.AlreadyExists, "are added where another submit put a file, so revert them, sync and check the files out"); error.HasValue())
	{
		return std::move(*error);
	}

	if (Optional<DepotError> error = MakeGroupError(EErrorCode::NeedsResolve, refusals.NeedsResolve, "need resolve"); error.HasValue())
	{
		return std::move(*error);
	}

	if (Optional<DepotError> error = MakeGroupError(EErrorCode::OutOfDate, refusals.OutOfDate, "changed since they were opened, so sync and resolve them"); error.HasValue())
	{
		return std::move(*error);
	}

	if (Optional<DepotError> error = MakeGroupError(EErrorCode::InvalidArgument, refusals.WrongAction, "are opened with another action or move source"); error.HasValue())
	{
		return std::move(*error);
	}

	if (Optional<DepotError> error = MakeGroupError(EErrorCode::InvalidArgument, refusals.HalfMove, "are one half of a move submitted without the other"); error.HasValue())
	{
		return std::move(*error);
	}

	return check;
}

struct CommittedKey
{
	ChangeId Change = {};
	WorkspaceId Workspace = {};
	uint64 Time = 0;
};

DepotResult<Optional<CommittedKey>> FindCommittedKey(Database& database, StringView key_text)
{
	CR_TRY_ASSIGN(Statement find, database.Prepare("SELECT Id, Workspace, Time FROM Changes WHERE SubmitKey = ?1"));
	CR_TRY(find.BindText(1, key_text));
	CR_TRY_ASSIGN(const bool found, find.Step());

	if (!found)
	{
		return Optional<CommittedKey>();
	}

	CommittedKey committed;
	committed.Change = find.GetId<ChangeId>(0);
	committed.Workspace = find.IsColumnNull(1) ? WorkspaceId{} : find.GetId<WorkspaceId>(1);
	committed.Time = find.GetUInt64(2);

	return Optional<CommittedKey>(committed);
}

struct StoredPlan
{
	WorkspaceId Workspace = {};
	PendingChangeId Change = {};
	String Description;
	Array<DepotSubmitFile> Files;
};

DepotResult<StoredPlan> ReadStoredPlan(Database& database, StringView key_text)
{
	StoredPlan plan;

	{
		CR_TRY_ASSIGN(
			Statement header,
			database.Prepare("SELECT Workspace, PendingChange, Description FROM SubmitPlans WHERE Key = ?1"));
		CR_TRY(header.BindText(1, key_text));
		CR_TRY_ASSIGN(const bool found, header.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "No submit was begun with key {}, so begin it again", key_text);
		}

		plan.Workspace = header.GetId<WorkspaceId>(0);
		plan.Change = header.GetId<PendingChangeId>(1);
		plan.Description = header.GetText(2);
	}

	CR_TRY_ASSIGN(
		Statement files,
		database.Prepare("SELECT Path, Action, BaseChange, TypeBase, TypeFlags, KeepHead, Content, Size, MoveSource "
		                 "FROM SubmitPlanFiles WHERE Plan = ?1 ORDER BY Idx"));
	CR_TRY(files.BindText(1, key_text));

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, files.Step());

		if (!has_row)
		{
			break;
		}

		DepotSubmitFile& file = plan.Files.EmplaceBack();
		file.Path = files.GetText(0);
		file.Action = static_cast<EFileAction>(files.GetInt64(1));
		file.BaseChange = files.GetId<ChangeId>(2);
		file.Type = ReadFileType(files, 3);
		file.Content = ReadHashBlob(files, 6);
		file.Size = files.GetUInt64(7);
		file.MoveSource = files.GetText(8);
	}

	return plan;
}

DepotResult<> WritePlan(
	Database& writer,
	const DepotSubmitPlan& plan,
	Span<const DepotSubmitFile> files,
	StringView key_text,
	uint64 now)
{
	{
		CR_TRY_ASSIGN(Statement owner, writer.Prepare("SELECT Workspace FROM SubmitPlans WHERE Key = ?1"));
		CR_TRY(owner.BindText(1, key_text));
		CR_TRY_ASSIGN(const bool found, owner.Step());

		if (found && owner.GetId<WorkspaceId>(0) != plan.Workspace)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The submit key {} was used by another workspace", key_text);
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement remove,
			writer.Prepare("DELETE FROM SubmitPlans WHERE Workspace = ?2 AND (Key = ?1 OR PendingChange = ?3)"));
		CR_TRY(remove.BindAll(key_text, plan.Workspace, plan.Change));
		CR_TRY(remove.Run());
	}

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer.Prepare("INSERT INTO SubmitPlans (Key, Workspace, PendingChange, User, Description, CreatedTime) "
			               "VALUES (?1, ?2, ?3, ?4, ?5, ?6)"));
		CR_TRY(insert.BindAll(key_text, plan.Workspace, plan.Change, plan.User, plan.Description.View(), now));
		CR_TRY(insert.Run());
	}

	CR_TRY_ASSIGN(
		Statement insert_file,
		writer.Prepare("INSERT INTO SubmitPlanFiles (Plan, Idx, Path, Action, BaseChange, TypeBase, TypeFlags, KeepHead, "
		               "Content, Size, MoveSource) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)"));

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotSubmitFile& file = files[index];
		insert_file.Reset();
		CR_TRY(insert_file.BindAll(key_text, index, file.Path.View(), static_cast<int64>(file.Action), file.BaseChange));
		CR_TRY(BindFileType(insert_file, 6, file.Type));

		if (HasContent(file.Action))
		{
			CR_TRY(insert_file.BindBlob(9, HashBlob(file.Content)));
		}
		else
		{
			CR_TRY(insert_file.BindNull(9));
		}

		CR_TRY(insert_file.BindUInt64(10, file.Size));
		CR_TRY(insert_file.BindText(11, file.MoveSource.View()));
		CR_TRY(insert_file.Run());
	}

	return {};
}

} // namespace

DepotResult<DepotBeginResult> Depot::BeginSubmit(const DepotSubmitPlan& plan)
{
	if (plan.SubmitKey == UUID::Invalid())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A submit needs a submit key");
	}

	const String key_text = plan.SubmitKey.ToString();
	DepotBeginResult result;
	Array<ChunkedContentView> contents;
	HashSet<ContentHash> named;
	Array<DepotSubmitFile> files;
	files.Reserve(plan.Files.Size());

	for (const DepotSubmitFile& file : plan.Files)
	{
		DepotSubmitFile& copy = files.EmplaceBack();
		copy.Path = file.Path;
		copy.Action = file.Action;
		copy.BaseChange = file.BaseChange;
		copy.Type = file.Type;
		copy.Content = file.Content;
		copy.Size = file.Size;
		copy.MoveSource = file.MoveSource;
	}

	CR_TRY(CheckDescription(plan.Description.View()));
	CR_TRY_ASSIGN(const Array<String> folded_paths, CheckPlanFiles(plan.Files, true));

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY_ASSIGN(const Optional<CommittedKey> committed, FindCommittedKey(reader.Get(), key_text.View()));

		if (committed.HasValue())
		{
			if (committed->Workspace != plan.Workspace)
			{
				return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The submit key {} was used by another workspace", key_text);
			}

			result.Submitted = committed->Change;

			return result;
		}

		CR_TRY_ASSIGN(
			const SubmitCheck check,
			CheckSubmit(reader.Get(), plan.Workspace, plan.User, plan.Change, plan.Files, folded_paths, ESubmitStage::Begin));
		result.Stream = check.Stream;
		CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(reader.Get(), false));

		for (size_t index = 0; index < files.Size(); ++index)
		{
			DepotSubmitFile& file = files[index];

			if (!CarriesSourceContent(plan.Files[index]))
			{
				continue;
			}

			const SubmitTarget& target = check.Targets[index];
			const String source_folded = FoldPathCase(file.MoveSource.View());
			CR_TRY_ASSIGN(const Optional<DepotFileRow> source, statements.FindFile(check.Stream, source_folded.View()));
			Optional<DepotRevisionRow> revision;

			if (source.HasValue())
			{
				CR_TRY_ASSIGN(revision, statements.FindRevisionAt(source->Id, target.SourceBase));
			}

			if (!revision.HasValue() || !HasContent(revision->Action))
			{
				return CR_MAKE_DEPOT_ERROR(InvalidArgument, "{} names no content and its source {} has none to give it", file.Path, file.MoveSource);
			}

			file.Content = revision->Content;
			file.Size = revision->Size;
		}
	}

	for (const DepotSubmitFile& file : plan.Files)
	{
		if (HasContent(file.Action) && !file.Chunks.IsEmpty() && named.Insert(file.Content))
		{
			ChunkedContentView& content = contents.EmplaceBack();
			content.Id = file.Content;
			content.Size = file.Size;
			content.Chunks = Span<const ContentChunk>(file.Chunks.Data(), file.Chunks.Size());
		}
	}

	{
		const uint64 now = NowSeconds();
		DatabasePool::WriterAccess writer = mPool.AcquireWriter();
		CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
		CR_TRY(ReadOwnedWorkspace(writer.Get(), plan.Workspace, plan.User));
		CR_TRY(InsertContents(writer.Get(), contents));
		CR_TRY(WritePlan(writer.Get(), plan, files, key_text.View(), now));

		{
			CR_TRY_ASSIGN(ChunkStagingStatements staging, ChunkStagingStatements::Prepare(writer.Get()));

			for (const ChunkedContentView& content : contents)
			{
				CR_TRY(staging.Touch(content.Id, now));
			}
		}

		CR_TRY(transaction.Commit());
	}

	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Statement has_chunk, reader->Prepare("SELECT 1 FROM Chunks WHERE Hash = ?1"));
	HashSet<ContentHash> checked;

	for (const ChunkedContentView& content : contents)
	{
		for (const ContentChunk& chunk : content.Chunks)
		{
			if (!checked.Insert(chunk.Hash))
			{
				continue;
			}

			has_chunk.Reset();
			CR_TRY(has_chunk.BindBlob(1, HashBlob(chunk.Hash)));
			CR_TRY_ASSIGN(const bool found, has_chunk.Step());

			if (!found)
			{
				result.MissingChunks.PushBack(chunk.Hash);
			}
		}
	}

	return result;
}

DepotResult<> Depot::ForEachUnverifiedContent(const UUID& submit_key, DepotChunkListCallback on_content)
{
	const String key_text = submit_key.ToString();
	Array<ChunkedContent> unverified;

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY_ASSIGN(const StoredPlan plan, ReadStoredPlan(reader.Get(), key_text.View()));
		CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(reader.Get()));
		HashSet<ContentHash> seen;

		for (const DepotSubmitFile& file : plan.Files)
		{
			if (!HasContent(file.Action) || !seen.Insert(file.Content))
			{
				continue;
			}

			CR_TRY_ASSIGN(const Optional<ContentRow> row, statements.Find(file.Content));

			if (row.HasValue() && !row->bVerified)
			{
				if (row->NumChunks == 1)
				{
					CR_TRY_ASSIGN(const bool exact_chunk, statements.HasEveryChunk(file.Content));

					if (exact_chunk)
					{
						continue;
					}
				}

				CR_TRY(statements.ReadChunkList(file.Content, unverified.EmplaceBack()));
			}
		}
	}

	for (const ChunkedContent& content : unverified)
	{
		CR_TRY(on_content(content));
	}

	return {};
}

DepotResult<> Depot::ForEachUnverifiedContent(
	WorkspaceId workspace,
	UserId user,
	const UUID& submit_key,
	DepotChunkListCallback on_content)
{
	const String key_text = submit_key.ToString();
	Array<ChunkedContent> unverified;

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY(ReadOwnedWorkspace(reader.Get(), workspace, user));
		CR_TRY_ASSIGN(const StoredPlan plan, ReadStoredPlan(reader.Get(), key_text.View()));

		if (plan.Workspace != workspace)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The submit key {} was begun for another workspace", key_text);
		}

		CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(reader.Get()));
		HashSet<ContentHash> seen;

		for (const DepotSubmitFile& file : plan.Files)
		{
			if (!HasContent(file.Action) || !seen.Insert(file.Content))
			{
				continue;
			}

			CR_TRY_ASSIGN(const Optional<ContentRow> row, statements.Find(file.Content));

			if (row.HasValue() && !row->bVerified)
			{
				if (row->NumChunks == 1)
				{
					CR_TRY_ASSIGN(const bool exact_chunk, statements.HasEveryChunk(file.Content));

					if (exact_chunk)
					{
						continue;
					}
				}

				CR_TRY(statements.ReadChunkList(file.Content, unverified.EmplaceBack()));
			}
		}
	}

	for (const ChunkedContent& content : unverified)
	{
		CR_TRY(on_content(content));
	}

	return {};
}

DepotResult<DepotCommitResult> Depot::CommitSubmit(
	WorkspaceId workspace,
	UserId user,
	const UUID& submit_key,
	PendingChangeId change)
{
	if (submit_key == UUID::Invalid())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A submit needs a submit key");
	}

	const String key_text = submit_key.ToString();
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	Database& database = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));
	CR_TRY_ASSIGN(const Optional<CommittedKey> committed, FindCommittedKey(database, key_text.View()));

	if (committed.HasValue())
	{
		if (committed->Workspace != workspace)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The submit key {} was used by another workspace", key_text);
		}

		return DepotCommitResult{committed->Change, committed->Time, true};
	}

	CR_TRY_ASSIGN(const StoredPlan plan, ReadStoredPlan(database, key_text.View()));

	if (plan.Workspace != workspace || plan.Change != change)
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"The submit key {} was begun for another workspace or pending change",
			key_text);
	}

	CR_TRY_ASSIGN(const Array<String> folded_paths, CheckPlanFiles(plan.Files, false));
	CR_TRY_ASSIGN(const SubmitCheck check, CheckSubmit(database, workspace, user, change, plan.Files, folded_paths, ESubmitStage::Commit));

	{
		CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(database));
		CR_TRY_ASSIGN(Statement verify_single, database.Prepare("UPDATE Contents SET Verified = 1 WHERE Id = ?1 AND NumChunks = 1"));
		Array<String> missing;
		Array<String> mismatched;

		for (const DepotSubmitFile& file : plan.Files)
		{
			if (!HasContent(file.Action))
			{
				continue;
			}

			CR_TRY_ASSIGN(const Optional<ContentRow> row, statements.Find(file.Content));

			if (!row.HasValue() || row->Size != file.Size)
			{
				mismatched.PushBack(file.Path);

				continue;
			}

			CR_TRY_ASSIGN(const bool complete, statements.HasEveryChunk(file.Content));

			if (!complete)
			{
				missing.PushBack(file.Path);
			}
			else if (!row->bVerified)
			{
				if (row->NumChunks == 1)
				{
					verify_single.Reset();
					CR_TRY(verify_single.BindBlob(1, HashBlob(file.Content)));
					CR_TRY(verify_single.Run());
				}
				else
				{
					mismatched.PushBack(file.Path);
				}
			}
		}

		if (!missing.IsEmpty())
		{
			return CR_MAKE_DEPOT_ERROR(
					   MissingChunks,
					   "{} of the files name chunks not uploaded yet, {} first, so begin the submit again",
					   missing.Size(),
					   missing[0])
			    .WithPaths(std::move(missing));
		}

		if (!mismatched.IsEmpty())
		{
			return CR_MAKE_DEPOT_ERROR(
					   ContentMismatch,
					   "{} of the files have chunks not known to make up their content, {} first",
					   mismatched.Size(),
					   mismatched[0])
			    .WithPaths(std::move(mismatched));
		}
	}

	DepotCommitResult result;
	result.Time = NowSeconds();

	{
		CR_TRY_ASSIGN(
			Statement next,
			database.Prepare("UPDATE Server SET NextChange = NextChange + 1 WHERE Key = 1 RETURNING NextChange - 1"));
		CR_TRY_ASSIGN(const bool has_row, next.Step());

		if (!has_row)
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "The database has no change counter");
		}

		result.Change = next.GetId<ChangeId>(0);
		next.Reset();
	}

	{
		CR_TRY_ASSIGN(
			Statement insert,
			database.Prepare("INSERT INTO Changes (Id, Stream, User, Workspace, WorkspaceName, Time, Description, "
			                 "SubmitKey) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)"));
		CR_TRY(insert.BindAll(
			result.Change,
			check.Stream,
			user,
			workspace,
			check.WorkspaceName.View(),
			result.Time,
			plan.Description.View(),
			key_text.View()));
		CR_TRY(insert.Run());
	}

	{
		CR_TRY_ASSIGN(
			Statement insert_file,
			database.Prepare("INSERT INTO Files (Stream, Path, FoldedPath, HeadChange, HeadAction) "
			                 "VALUES (?1, ?2, ?3, ?4, ?5)"));
		CR_TRY_ASSIGN(
			Statement update_file,
			database.Prepare("UPDATE Files SET Path = CASE WHEN ?5 THEN ?2 ELSE Path END, HeadChange = ?3, HeadAction = ?4 "
			                 "WHERE Id = ?1"));
		CR_TRY_ASSIGN(
			Statement insert_revision,
			database.Prepare("INSERT INTO Revisions (File, Change, Number, Action, TypeBase, TypeFlags, KeepHead, "
			                 "Content, Size, SourceFile) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)"));
		CR_TRY_ASSIGN(
			Statement prune_keep_head,
			database.Prepare("UPDATE Revisions SET Content = NULL WHERE File = ?1 AND Content IS NOT NULL "
			                 "AND Change NOT IN (SELECT Change FROM Revisions WHERE File = ?1 AND Content IS NOT NULL "
			                 "ORDER BY Change DESC LIMIT ?2)"));
		CR_TRY_ASSIGN(
			Statement remove_opened,
			database.Prepare("DELETE FROM Opened WHERE Workspace = ?1 AND FoldedPath = ?2"));
		CR_TRY_ASSIGN(Statement remove_lock, database.Prepare("DELETE FROM Locks WHERE File = ?1 AND Workspace = ?2"));
		CR_TRY_ASSIGN(ChunkStagingStatements staging, ChunkStagingStatements::Prepare(database));
		HashSet<ContentHash> made_permanent;

		for (size_t index = 0; index < plan.Files.Size(); ++index)
		{
			const DepotSubmitFile& file = plan.Files[index];
			const SubmitTarget& target = check.Targets[index];
			FileId file_id = target.File;

			if (target.bHasFile)
			{
				const bool renames = file.Action == EFileAction::Add || file.Action == EFileAction::MoveAdd;
				update_file.Reset();
				CR_TRY(update_file.BindAll(file_id, file.Path.View(), result.Change, static_cast<int64>(file.Action), renames));
				CR_TRY(update_file.Run());
				remove_lock.Reset();
				CR_TRY(remove_lock.BindAll(file_id, workspace));
				CR_TRY(remove_lock.Run());
			}
			else
			{
				insert_file.Reset();
				CR_TRY(insert_file.BindAll(
					check.Stream,
					file.Path.View(),
					target.Folded.View(),
					result.Change,
					static_cast<int64>(file.Action)));
				CR_TRY(insert_file.Run());
				file_id = static_cast<FileId>(database.GetLastInsertRowId());
			}

			insert_revision.Reset();
			CR_TRY(insert_revision.BindAll(file_id, result.Change, target.HeadNumber + 1, static_cast<int64>(file.Action)));
			CR_TRY(BindFileType(insert_revision, 5, target.OpenedType));

			if (HasContent(file.Action))
			{
				CR_TRY(insert_revision.BindBlob(8, HashBlob(file.Content)));
			}
			else
			{
				CR_TRY(insert_revision.BindNull(8));
			}

			CR_TRY(insert_revision.BindUInt64(9, file.Size));

			if (target.bCaseOnlyMove)
			{
				CR_TRY(insert_revision.BindId(10, file_id));
			}
			else if (target.SourceIndex != kInvalidIndex)
			{
				CR_TRY(insert_revision.BindId(10, check.Targets[target.SourceIndex].File));
			}
			else
			{
				CR_TRY(insert_revision.BindNull(10));
			}

			CR_TRY(insert_revision.Run());

			if (target.OpenedType.KeepHead > 0)
			{
				prune_keep_head.Reset();
				CR_TRY(prune_keep_head.BindAll(file_id, static_cast<int64>(target.OpenedType.KeepHead)));
				CR_TRY(prune_keep_head.Run());
			}

			remove_opened.Reset();
			CR_TRY(remove_opened.BindAll(workspace, target.Folded.View()));
			CR_TRY(remove_opened.Run());

			if (HasContent(file.Action) && made_permanent.Insert(file.Content))
			{
				CR_TRY(staging.MakePermanent(file.Content));
			}
		}
	}

	if (change != kDefaultPendingChange)
	{
		{
			CR_TRY_ASSIGN(Statement remove_shelf, database.Prepare("DELETE FROM Shelves WHERE PendingChange = ?1"));
			CR_TRY(remove_shelf.BindId(1, change));
			CR_TRY(remove_shelf.Run());
		}

		CR_TRY_ASSIGN(
			Statement remove_pending,
			database.Prepare("DELETE FROM PendingChanges WHERE Id = ?1 AND NOT EXISTS "
			                 "(SELECT 1 FROM Opened WHERE Workspace = ?2 AND PendingChange = ?1)"));
		CR_TRY(remove_pending.BindAll(change, workspace));
		CR_TRY(remove_pending.Run());
	}

	{
		CR_TRY_ASSIGN(Statement remove_plan, database.Prepare("DELETE FROM SubmitPlans WHERE Key = ?1"));
		CR_TRY(remove_plan.BindText(1, key_text.View()));
		CR_TRY(remove_plan.Run());
	}

	CR_TRY(transaction.Commit());

	return result;
}

DepotResult<uint64> Depot::RemoveStalePlans(uint64 time)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Statement statement, writer->Prepare("DELETE FROM SubmitPlans WHERE CreatedTime < ?1"));
	CR_TRY(statement.BindUInt64(1, time));
	CR_TRY(statement.Run());

	return static_cast<uint64>(writer->GetNumChanges());
}

} // namespace CR

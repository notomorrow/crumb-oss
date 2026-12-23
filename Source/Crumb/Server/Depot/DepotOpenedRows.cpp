// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/DepotOpenedRows.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Depot/DepotStream.hpp>

namespace CR::DepotDetail {

namespace {

String FolderEnd(StringView folded_path)
{
	return Format("{}{}", folded_path, static_cast<char>('/' + 1));
}

DepotResult<> BindOptionalText(Statement& statement, int32 index, StringView text)
{
	if (text.IsEmpty())
	{
		return statement.BindNull(index);
	}

	return statement.BindText(index, text);
}

DepotResult<> BindOpenedColumns(Statement& statement, WorkspaceId workspace, const DepotOpenedRow& row)
{
	const DepotOpenedFile& file = row.File;
	CR_TRY(statement.BindId(1, workspace));
	CR_TRY(statement.BindText(2, row.Folded.View()));
	CR_TRY(statement.BindText(3, file.Path.View()));
	CR_TRY(statement.BindId(4, file.Change));
	CR_TRY(statement.BindInt64(5, static_cast<int64>(file.Action)));
	CR_TRY(statement.BindId(6, file.BaseChange));
	CR_TRY(BindFileType(statement, 7, file.Type));
	CR_TRY(BindOptionalText(statement, 10, file.MoveSource.View()));
	CR_TRY(BindOptionalText(statement, 11, file.MoveTarget.View()));
	CR_TRY(statement.BindInt64(12, file.bNeedsResolve ? 1 : 0));

	if (row.LockFile == FileId{})
	{
		CR_TRY(statement.BindNull(13));
	}
	else
	{
		CR_TRY(statement.BindId(13, row.LockFile));
	}

	return {};
}

} // namespace

void ReadOpenedRow(const Statement& statement, DepotOpenedFile& out_file)
{
	out_file.Path = statement.GetText(0);
	out_file.Change = statement.GetId<PendingChangeId>(1);
	out_file.Action = static_cast<EFileAction>(statement.GetInt64(2));
	out_file.BaseChange = statement.GetId<ChangeId>(3);
	out_file.Type = ReadFileType(statement, 4);
	out_file.MoveSource = statement.IsColumnNull(7) ? StringView() : statement.GetText(7);
	out_file.bNeedsResolve = statement.GetInt64(9) != 0;
	out_file.MoveTarget = statement.IsColumnNull(10) ? StringView() : statement.GetText(10);
	out_file.bLocked = statement.GetInt64(11) != 0;
	out_file.HeadChange = statement.GetId<ChangeId>(12);
	out_file.LockWorkspaceName = statement.IsColumnNull(13) ? StringView() : statement.GetText(13);
	out_file.LockUserName = statement.IsColumnNull(14) ? StringView() : statement.GetText(14);
	out_file.LockTime = statement.GetUInt64(15);
}

DepotResult<DepotOpenedStatements> DepotOpenedStatements::Prepare(Database& database, bool for_writing)
{
	DepotOpenedStatements statements;
	statements.mpDatabase = &database;
	CR_TRY_ASSIGN(
		statements.mFindFile,
		database.Prepare("SELECT f.Id, f.Path, f.HeadChange, f.HeadAction, r.Number, r.TypeBase, r.TypeFlags, r.KeepHead "
		                 "FROM Files f JOIN Revisions r ON r.File = f.Id AND r.Change = f.HeadChange "
		                 "WHERE f.Stream = ?1 AND f.FoldedPath = ?2"));
	CR_TRY_ASSIGN(
		statements.mFindRevisionAt,
		database.Prepare("SELECT Change, Action, TypeBase, TypeFlags, KeepHead, Content, Size FROM Revisions "
		                 "WHERE File = ?1 AND Change <= ?2 ORDER BY Change DESC LIMIT 1"));
	CR_TRY_ASSIGN(
		statements.mFindOpened,
		database.Prepare(Format("{}WHERE o.Workspace = ?1 AND o.FoldedPath = ?2", kOpenedSelect).View()));
	CR_TRY_ASSIGN(
		statements.mFindLock,
		database.Prepare("SELECT l.Workspace, l.Time, w.Name, w.Owner, u.Name FROM Locks l "
		                 "JOIN Workspaces w ON w.Id = l.Workspace JOIN Users u ON u.Id = w.Owner WHERE l.File = ?1"));
	CR_TRY_ASSIGN(
		statements.mFileBelow,
		database.Prepare("SELECT 1 FROM Files WHERE Stream = ?1 AND FoldedPath > ?2 AND FoldedPath < ?3 "
		                 "AND HeadAction NOT IN (2, 4) LIMIT 1"));
	CR_TRY_ASSIGN(
		statements.mOpenedBelow,
		database.Prepare("SELECT 1 FROM Opened WHERE Workspace = ?1 AND FoldedPath > ?2 AND FoldedPath < ?3 "
		                 "AND Action NOT IN (2, 4) LIMIT 1"));

	if (!for_writing)
	{
		return statements;
	}

	CR_TRY_ASSIGN(statements.mInsertLock, database.Prepare("INSERT INTO Locks (File, Workspace, Time) VALUES (?1, ?2, ?3)"));
	CR_TRY_ASSIGN(statements.mDeleteLock, database.Prepare("DELETE FROM Locks WHERE File = ?1 AND Workspace = ?2"));
	CR_TRY_ASSIGN(
		statements.mInsertOpened,
		database.Prepare("INSERT INTO Opened (Workspace, FoldedPath, Path, PendingChange, Action, BaseChange, TypeBase, "
		                 "TypeFlags, KeepHead, MoveSource, MoveTarget, NeedsResolve, LockFile) "
		                 "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13)"));
	CR_TRY_ASSIGN(
		statements.mUpdateOpened,
		database.Prepare("UPDATE Opened SET Path = ?3, PendingChange = ?4, Action = ?5, BaseChange = ?6, TypeBase = ?7, "
		                 "TypeFlags = ?8, KeepHead = ?9, MoveSource = ?10, MoveTarget = ?11, NeedsResolve = ?12, LockFile = ?13 "
		                 "WHERE Workspace = ?1 AND FoldedPath = ?2"));
	CR_TRY_ASSIGN(statements.mDeleteOpened, database.Prepare("DELETE FROM Opened WHERE Workspace = ?1 AND FoldedPath = ?2"));

	return statements;
}

DepotResult<Optional<DepotFileRow>> DepotOpenedStatements::FindFile(StreamId stream, StringView folded)
{
	mFindFile.Reset();
	CR_TRY(mFindFile.BindAll(stream, folded));
	CR_TRY_ASSIGN(const bool found, mFindFile.Step());

	if (!found)
	{
		mFindFile.Reset();

		return Optional<DepotFileRow>();
	}

	DepotFileRow row;
	row.Id = mFindFile.GetId<FileId>(0);
	row.Path = mFindFile.GetText(1);
	row.HeadChange = mFindFile.GetId<ChangeId>(2);
	row.HeadAction = static_cast<EFileAction>(mFindFile.GetInt64(3));
	row.HeadNumber = static_cast<uint32>(mFindFile.GetInt64(4));
	row.HeadType = ReadFileType(mFindFile, 5);
	mFindFile.Reset();

	return Optional<DepotFileRow>(std::move(row));
}

DepotResult<Optional<DepotRevisionRow>> DepotOpenedStatements::FindRevisionAt(FileId file, ChangeId change)
{
	mFindRevisionAt.Reset();
	CR_TRY(mFindRevisionAt.BindAll(file, change));
	CR_TRY_ASSIGN(const bool found, mFindRevisionAt.Step());

	if (!found)
	{
		mFindRevisionAt.Reset();

		return Optional<DepotRevisionRow>();
	}

	DepotRevisionRow row;
	row.Change = mFindRevisionAt.GetId<ChangeId>(0);
	row.Action = static_cast<EFileAction>(mFindRevisionAt.GetInt64(1));
	row.Type = ReadFileType(mFindRevisionAt, 2);
	row.Content = ReadHashBlob(mFindRevisionAt, 5);
	row.Size = mFindRevisionAt.GetUInt64(6);
	mFindRevisionAt.Reset();

	return Optional<DepotRevisionRow>(row);
}

DepotResult<Optional<DepotOpenedRow>> DepotOpenedStatements::FindOpened(WorkspaceId workspace, StringView folded)
{
	mFindOpened.Reset();
	CR_TRY(mFindOpened.BindAll(workspace, folded));
	CR_TRY_ASSIGN(const bool found, mFindOpened.Step());

	if (!found)
	{
		mFindOpened.Reset();

		return Optional<DepotOpenedRow>();
	}

	DepotOpenedRow row;
	row.Folded = folded;
	ReadOpenedRow(mFindOpened, row.File);
	row.LockFile = mFindOpened.GetId<FileId>(kOpenedLockFileColumn);
	mFindOpened.Reset();

	return Optional<DepotOpenedRow>(std::move(row));
}

DepotResult<Optional<DepotLockHolder>> DepotOpenedStatements::FindLock(FileId file)
{
	mFindLock.Reset();
	CR_TRY(mFindLock.BindId(1, file));
	CR_TRY_ASSIGN(const bool found, mFindLock.Step());

	if (!found)
	{
		mFindLock.Reset();

		return Optional<DepotLockHolder>();
	}

	DepotLockHolder holder;
	holder.Workspace = mFindLock.GetId<WorkspaceId>(0);
	holder.Since = mFindLock.GetUInt64(1);
	holder.WorkspaceName = mFindLock.GetText(2);
	holder.User = mFindLock.GetId<UserId>(3);
	holder.UserName = mFindLock.GetText(4);
	mFindLock.Reset();

	return Optional<DepotLockHolder>(std::move(holder));
}

DepotResult<bool> DepotOpenedStatements::HasFileBelow(StreamId stream, WorkspaceId workspace, StringView folded)
{
	const String start = Format("{}/", folded);
	const String end = FolderEnd(folded);

	mFileBelow.Reset();
	CR_TRY(mFileBelow.BindAll(stream, start.View(), end.View()));
	CR_TRY_ASSIGN(const bool file_below, mFileBelow.Step());
	mFileBelow.Reset();

	if (file_below)
	{
		return true;
	}

	mOpenedBelow.Reset();
	CR_TRY(mOpenedBelow.BindAll(workspace, start.View(), end.View()));
	CR_TRY_ASSIGN(const bool opened_below, mOpenedBelow.Step());
	mOpenedBelow.Reset();

	return opened_below;
}

DepotResult<bool> DepotOpenedStatements::IsFileOrOpened(StreamId stream, WorkspaceId workspace, StringView folded)
{
	CR_TRY_ASSIGN(const Optional<DepotFileRow> file, FindFile(stream, folded));

	if (file.HasValue() && file->IsLive())
	{
		return true;
	}

	CR_TRY_ASSIGN(const Optional<DepotOpenedRow> opened, FindOpened(workspace, folded));

	return opened.HasValue() && !IsRemovingAction(opened->File.Action);
}

DepotResult<> DepotOpenedStatements::InsertLock(FileId file, WorkspaceId workspace, uint64 time)
{
	mInsertLock.Reset();
	CR_TRY(mInsertLock.BindAll(file, workspace, time));

	return mInsertLock.Run();
}

DepotResult<bool> DepotOpenedStatements::DeleteLock(FileId file, WorkspaceId workspace)
{
	mDeleteLock.Reset();
	CR_TRY(mDeleteLock.BindAll(file, workspace));
	CR_TRY(mDeleteLock.Run());

	return mpDatabase->GetNumChanges() > 0;
}

DepotResult<> DepotOpenedStatements::InsertOpened(WorkspaceId workspace, const DepotOpenedRow& row)
{
	mInsertOpened.Reset();
	CR_TRY(BindOpenedColumns(mInsertOpened, workspace, row));

	return mInsertOpened.Run();
}

DepotResult<> DepotOpenedStatements::UpdateOpened(WorkspaceId workspace, const DepotOpenedRow& row)
{
	mUpdateOpened.Reset();
	CR_TRY(BindOpenedColumns(mUpdateOpened, workspace, row));

	return mUpdateOpened.Run();
}

DepotResult<> DepotOpenedStatements::DeleteOpened(WorkspaceId workspace, StringView folded)
{
	mDeleteOpened.Reset();
	CR_TRY(mDeleteOpened.BindAll(workspace, folded));

	return mDeleteOpened.Run();
}

bool IsCaseOnlyMove(const DepotOpenedRow& row)
{
	return row.File.Action == EFileAction::MoveAdd && FoldPathCase(row.File.MoveSource.View()) == row.Folded;
}

String GetBaseHolderPath(const DepotOpenedRow& row)
{
	if (row.File.Action == EFileAction::MoveAdd && !IsCaseOnlyMove(row))
	{
		return FoldPathCase(row.File.MoveSource.View());
	}

	return row.Folded;
}

DepotResult<Array<DepotRevertedFile>> RevertOpenedRows(
	DepotOpenedStatements& statements,
	WorkspaceId workspace,
	Span<const String> folded_paths)
{
	Array<DepotRevertedFile> reverted;
	Array<String> pending(folded_paths.Data(), folded_paths.Size());
	HashSet<String> done;

	for (size_t index = 0; index < pending.Size(); ++index)
	{
		const String folded = pending[index];

		if (!done.Insert(folded))
		{
			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotOpenedRow> row, statements.FindOpened(workspace, folded.View()));

		if (!row.HasValue())
		{
			continue;
		}

		if (row->File.Action == EFileAction::MoveAdd && !IsCaseOnlyMove(*row))
		{
			pending.PushBack(FoldPathCase(row->File.MoveSource.View()));
		}
		else if (row->File.Action == EFileAction::MoveDelete && !row->File.MoveTarget.IsEmpty())
		{
			pending.PushBack(FoldPathCase(row->File.MoveTarget.View()));
		}

		CR_TRY(statements.DeleteOpened(workspace, folded.View()));
		DepotRevertedFile& file = reverted.EmplaceBack();
		file.File = row->File;

		if (row->LockFile != FileId{})
		{
			CR_TRY_ASSIGN(file.bLockReleased, statements.DeleteLock(row->LockFile, workspace));
		}
	}

	return reverted;
}

void DepotRefusals::Add(EErrorCode code, StringView path, String reason)
{
	if (mNumRefused == 0)
	{
		mCode = code;
		mFirstReason = std::move(reason);
	}

	++mNumRefused;

	if (code == mCode)
	{
		mPaths.EmplaceBack(path);
	}
}

DepotError DepotRefusals::MakeError(StringView what)
{
	return DepotError(mCode, Format("{} of the files can't be {}: {}", mNumRefused, what, mFirstReason))
	    .WithPaths(std::move(mPaths));
}

String DescribeLockHolder(const DepotLockHolder& holder)
{
	return Format(
		"{} is locked by {} in workspace {} since {}",
		holder.Path,
		holder.UserName,
		holder.WorkspaceName,
		holder.Since);
}

void SetLockFields(DepotOpenedFile& file, const DepotLockHolder& holder)
{
	file.LockWorkspaceName = holder.WorkspaceName;
	file.LockUserName = holder.UserName;
	file.LockTime = holder.Since;
}

DepotResult<> CheckStreamOpen(Database& database, StreamId stream)
{
	CR_TRY_ASSIGN(const DepotStream record, ReadStream(database, stream));

	if (record.State != EStreamState::Open)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The stream {} is closed", record.Root);
	}

	return {};
}

DepotResult<> CheckPendingChange(Database& database, WorkspaceId workspace, PendingChangeId change)
{
	if (change == PendingChangeId{0})
	{
		return {};
	}

	CR_TRY_ASSIGN(Statement pending, database.Prepare("SELECT Workspace FROM PendingChanges WHERE Id = ?1"));
	CR_TRY(pending.BindId(1, change));
	CR_TRY_ASSIGN(const bool found, pending.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no pending change {}", change);
	}

	if (pending.GetId<WorkspaceId>(0) != workspace)
	{
		return CR_MAKE_DEPOT_ERROR(PermissionDenied, "The pending change {} belongs to another workspace", change);
	}

	return {};
}

DepotResult<Array<String>> FindOpenedPaths(
	Database& database,
	WorkspaceId workspace,
	Span<const PathPattern> patterns,
	Optional<PendingChangeId> only_change)
{
	DepotFileFilter filter;
	filter.Patterns = patterns;
	CR_TRY(ValidateFilter(filter));
	Array<String> folded_paths;

	if (patterns.IsEmpty())
	{
		return folded_paths;
	}

	CR_TRY_ASSIGN(
		Statement select,
		database.Prepare("SELECT FoldedPath FROM Opened WHERE Workspace = ?1 AND (?2 IS NULL OR PendingChange = ?2) "
		                 "ORDER BY FoldedPath"));
	CR_TRY(select.BindId(1, workspace));

	if (only_change.HasValue())
	{
		CR_TRY(select.BindId(2, *only_change));
	}

	const CompiledFileFilter compiled(filter);

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			return folded_paths;
		}

		const StringView folded = select.GetText(0);

		if (compiled.Takes(folded))
		{
			folded_paths.EmplaceBack(folded);
		}
	}
}

DepotResult<ChangeId> ReadNewestChange(Database& database)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare("SELECT NextChange - 1 FROM Server WHERE Key = 1"));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "The database has no change counter");
	}

	return statement.GetId<ChangeId>(0);
}

} // namespace CR::DepotDetail

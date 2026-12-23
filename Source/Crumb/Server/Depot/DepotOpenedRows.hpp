// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/Statement.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>
#include <Crumb/Server/Depot/DepotLock.hpp>
#include <Crumb/Server/Depot/DepotOpenedFile.hpp>

namespace CR::DepotDetail {

inline constexpr StringView kOpenedSelect =
	"SELECT o.Path, o.PendingChange, o.Action, o.BaseChange, o.TypeBase, o.TypeFlags, o.KeepHead, o.MoveSource, "
	"o.FoldedPath, o.NeedsResolve, o.MoveTarget, l.Workspace = o.Workspace, "
	"CASE WHEN fh.HeadAction IN (2, 4) THEN 0 ELSE fh.HeadChange END, lw.Name, lu.Name, l.Time, o.LockFile "
	"FROM Opened o JOIN Workspaces ow ON ow.Id = o.Workspace "
	"LEFT JOIN Files fh ON fh.Stream = ow.Stream AND fh.FoldedPath = o.FoldedPath "
	"LEFT JOIN Locks l ON l.File = o.LockFile LEFT JOIN Workspaces lw ON lw.Id = l.Workspace "
	"LEFT JOIN Users lu ON lu.Id = lw.Owner ";

inline constexpr int32 kOpenedFoldedPathColumn = 8;

inline constexpr int32 kOpenedLockFileColumn = 16;

inline constexpr StringView kStreamOpenedSelect =
	"SELECT o.Path, o.PendingChange, o.Action, o.BaseChange, o.TypeBase, o.TypeFlags, o.KeepHead, o.MoveSource, "
	"o.FoldedPath, o.NeedsResolve, o.MoveTarget, l.Workspace = o.Workspace, "
	"CASE WHEN fh.HeadAction IN (2, 4) THEN 0 ELSE fh.HeadChange END, lw.Name, lu.Name, l.Time, o.LockFile, "
	"ow.Id, ow.Name, ou.Name, ow.FoldedName "
	"FROM Opened o JOIN Workspaces ow ON ow.Id = o.Workspace JOIN Users ou ON ou.Id = ow.Owner "
	"LEFT JOIN Files fh ON fh.Stream = ow.Stream AND fh.FoldedPath = o.FoldedPath "
	"LEFT JOIN Locks l ON l.File = o.LockFile LEFT JOIN Workspaces lw ON lw.Id = l.Workspace "
	"LEFT JOIN Users lu ON lu.Id = lw.Owner ";

inline constexpr int32 kStreamOpenedWorkspaceIdColumn = 17;
inline constexpr int32 kStreamOpenedWorkspaceNameColumn = 18;
inline constexpr int32 kStreamOpenedOwnerNameColumn = 19;
inline constexpr int32 kStreamOpenedFoldedWorkspaceColumn = 20;

void ReadOpenedRow(const Statement& statement, DepotOpenedFile& out_file);

struct DepotFileRow
{
	FileId Id = {};
	String Path;
	ChangeId HeadChange = {};
	EFileAction HeadAction = EFileAction::Add;
	uint32 HeadNumber = 0;
	FileType HeadType;

	CR_FORCEINLINE bool IsLive() const
	{
		return !IsRemovingAction(HeadAction);
	}
};

struct DepotRevisionRow
{
	ChangeId Change = {};
	EFileAction Action = EFileAction::Add;
	FileType Type;
	ContentHash Content;
	uint64 Size = 0;
};

struct DepotOpenedRow
{
	String Folded;
	DepotOpenedFile File;
	FileId LockFile = {};
};

class DepotOpenedStatements
{
public:
	static DepotResult<DepotOpenedStatements> Prepare(Database& database, bool for_writing = true);

	DepotResult<Optional<DepotFileRow>> FindFile(StreamId stream, StringView folded);

	DepotResult<Optional<DepotRevisionRow>> FindRevisionAt(FileId file, ChangeId change);

	DepotResult<Optional<DepotOpenedRow>> FindOpened(WorkspaceId workspace, StringView folded);

	DepotResult<Optional<DepotLockHolder>> FindLock(FileId file);

	DepotResult<bool> HasFileBelow(StreamId stream, WorkspaceId workspace, StringView folded);

	DepotResult<bool> IsFileOrOpened(StreamId stream, WorkspaceId workspace, StringView folded);

	DepotResult<> InsertLock(FileId file, WorkspaceId workspace, uint64 time);

	DepotResult<bool> DeleteLock(FileId file, WorkspaceId workspace);

	DepotResult<> InsertOpened(WorkspaceId workspace, const DepotOpenedRow& row);

	DepotResult<> UpdateOpened(WorkspaceId workspace, const DepotOpenedRow& row);

	DepotResult<> DeleteOpened(WorkspaceId workspace, StringView folded);

private:
	Database* mpDatabase = nullptr;
	Statement mFindFile;
	Statement mFindRevisionAt;
	Statement mFindOpened;
	Statement mFindLock;
	Statement mFileBelow;
	Statement mOpenedBelow;
	Statement mInsertLock;
	Statement mDeleteLock;
	Statement mInsertOpened;
	Statement mUpdateOpened;
	Statement mDeleteOpened;
};

DepotResult<Array<DepotRevertedFile>> RevertOpenedRows(
	DepotOpenedStatements& statements,
	WorkspaceId workspace,
	Span<const String> folded_paths);

String GetBaseHolderPath(const DepotOpenedRow& row);

bool IsCaseOnlyMove(const DepotOpenedRow& row);

class DepotRefusals
{
public:
	void Add(EErrorCode code, StringView path, String reason);

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mNumRefused == 0;
	}

	DepotError MakeError(StringView what);

private:
	EErrorCode mCode = EErrorCode::Internal;
	String mFirstReason;
	Array<String> mPaths;
	size_t mNumRefused = 0;
};

String DescribeLockHolder(const DepotLockHolder& holder);

void SetLockFields(DepotOpenedFile& file, const DepotLockHolder& holder);

DepotResult<> CheckStreamOpen(Database& database, StreamId stream);

DepotResult<> CheckPendingChange(Database& database, WorkspaceId workspace, PendingChangeId change);

DepotResult<Array<String>> FindOpenedPaths(
	Database& database,
	WorkspaceId workspace,
	Span<const PathPattern> patterns,
	Optional<PendingChangeId> only_change);

DepotResult<ChangeId> ReadNewestChange(Database& database);

} // namespace CR::DepotDetail

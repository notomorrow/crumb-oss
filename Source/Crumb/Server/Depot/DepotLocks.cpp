// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotOpenedRows.hpp>
#include <Crumb/Server/Depot/DepotOpener.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

DepotResult<Array<DepotOpenedFile>> Depot::LockFiles(WorkspaceId workspace, UserId user, Span<const PathPattern> patterns)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY_ASSIGN(const Array<String> folded_paths, FindOpenedPaths(writer.Get(), workspace, patterns, {}));
	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(writer.Get()));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));
	DepotRefusals refusals;
	DepotOpener opener(statements, record, newest, refusals);
	Array<DepotOpenedFile> locked;

	for (const String& folded : folded_paths)
	{
		CR_TRY_ASSIGN(Optional<DepotOpenedRow> row, statements.FindOpened(workspace, folded.View()));

		if (!row.HasValue())
		{
			continue;
		}

		if (row->LockFile == FileId{})
		{
			row->File.Refusal = EErrorCode::NotFound;
			locked.PushBack(std::move(row->File));

			continue;
		}

		DepotOpenedFile answer = row->File;
		CR_TRY_ASSIGN(const bool taken, opener.TakeLock(row->LockFile, answer));

		if (taken)
		{
			CR_TRY_ASSIGN(const Optional<DepotOpenedRow> now, statements.FindOpened(workspace, folded.View()));
			answer = now.HasValue() ? now->File : answer;
		}

		locked.PushBack(std::move(answer));
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return locked;
}

DepotResult<DepotUnlockResult> Depot::UnlockFiles(
	WorkspaceId workspace,
	UserId user,
	Span<const PathPattern> patterns,
	bool force)
{
	DepotFileFilter filter;
	filter.Patterns = patterns;
	CR_TRY(ValidateFilter(filter));
	bool is_administrator = false;

	if (force)
	{
		CR_TRY_ASSIGN(is_administrator, IsAdministrator(user));
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));
	DepotUnlockResult result;

	if (patterns.IsEmpty())
	{
		return result;
	}

	struct FoundLock
	{
		FileId File = {};
		String Folded;
		DepotLockHolder Holder;
	};

	Array<FoundLock> found;

	CR_TRY_ASSIGN(
		Statement shared_rows,
		writer->Prepare("SELECT FoldedPath, TypeFlags FROM Opened WHERE Workspace = ?1 AND LockFile = ?2 ORDER BY FoldedPath"));

	const CompiledFileFilter compiled(filter);

	{
		CR_TRY_ASSIGN(
			Statement select,
			writer->Prepare("SELECT f.Id, f.FoldedPath, f.Path, l.Workspace, l.Time, w.Name, w.Owner, u.Name FROM Locks l "
			                "JOIN Files f ON f.Id = l.File JOIN Workspaces w ON w.Id = l.Workspace "
			                "JOIN Users u ON u.Id = w.Owner WHERE f.Stream = ?1 ORDER BY f.FoldedPath"));
		CR_TRY(select.BindId(1, record.Settings.Stream));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, select.Step());

			if (!has_row)
			{
				break;
			}

			const FileId file_id = select.GetId<FileId>(0);
			const String folded_file = select.GetText(1);
			const WorkspaceId holder_workspace = select.GetId<WorkspaceId>(3);
			bool matched = compiled.Takes(folded_file.View());

			if (!matched)
			{
				shared_rows.Reset();
				CR_TRY(shared_rows.BindAll(holder_workspace, file_id));

				while (!matched)
				{
					CR_TRY_ASSIGN(const bool has_opened, shared_rows.Step());

					if (!has_opened)
					{
						break;
					}

					matched = compiled.Takes(shared_rows.GetText(0));
				}

				shared_rows.Reset();
			}

			if (!matched)
			{
				continue;
			}

			FoundLock& lock = found.EmplaceBack();
			lock.File = file_id;
			lock.Folded = folded_file;
			lock.Holder.Path = select.GetText(2);
			lock.Holder.Workspace = holder_workspace;
			lock.Holder.Since = select.GetUInt64(4);
			lock.Holder.WorkspaceName = select.GetText(5);
			lock.Holder.User = select.GetId<UserId>(6);
			lock.Holder.UserName = select.GetText(7);
		}
	}

	if (force && !is_administrator)
	{
		for (const FoundLock& lock : found)
		{
			if (lock.Holder.Workspace != workspace && lock.Holder.User != user)
			{
				return CR_MAKE_DEPOT_ERROR(
						   PermissionDenied,
						   "{} is locked by {} in workspace {}, and only they or an administrator may break it",
						   lock.Holder.Path,
						   lock.Holder.UserName,
						   lock.Holder.WorkspaceName)
				    .WithPaths(Array<String>(1, lock.Holder.Path));
			}
		}
	}

	for (const FoundLock& lock : found)
	{
		Array<String> rows;
		bool exclusive = false;
		shared_rows.Reset();
		CR_TRY(shared_rows.BindAll(lock.Holder.Workspace, lock.File));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, shared_rows.Step());

			if (!has_row)
			{
				break;
			}

			rows.EmplaceBack(shared_rows.GetText(0));
			exclusive = exclusive || HasAllFlags(static_cast<EFileTypeFlags>(shared_rows.GetInt64(1)), EFileTypeFlags::Exclusive);
		}

		shared_rows.Reset();

		if (lock.Holder.Workspace == workspace)
		{
			if (exclusive)
			{
				continue;
			}

			CR_TRY(statements.DeleteLock(lock.File, workspace));

			for (const String& folded : rows)
			{
				CR_TRY_ASSIGN(const Optional<DepotOpenedRow> now, statements.FindOpened(workspace, folded.View()));

				if (now.HasValue())
				{
					result.Unlocked.PushBack(now->File);
				}
			}

			continue;
		}

		if (!force)
		{
			continue;
		}

		CR_TRY_ASSIGN(const Array<DepotRevertedFile> broken, RevertOpenedRows(statements, lock.Holder.Workspace, rows));
		CR_TRY(statements.DeleteLock(lock.File, lock.Holder.Workspace));

		for (const DepotRevertedFile& reverted : broken)
		{
			DepotBrokenOpen& open = result.Broken.EmplaceBack();
			open.File = reverted.File;
			open.Holder = lock.Holder;
			open.Holder.Path = reverted.File.Path;
		}

		if (broken.IsEmpty())
		{
			DepotBrokenOpen& open = result.Broken.EmplaceBack();
			open.File.Path = lock.Holder.Path;
			SetLockFields(open.File, lock.Holder);
			open.Holder = lock.Holder;
		}
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return result;
}

DepotResult<Optional<DepotLockHolder>> Depot::FindLock(StreamId stream, StringView path)
{
	CR_TRY_ASSIGN(const String folded, ValidateAndFoldPath(path));
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(reader.Get(), false));
	CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(stream, folded.View()));

	if (!file.HasValue())
	{
		return Optional<DepotLockHolder>();
	}

	CR_TRY_ASSIGN(Optional<DepotLockHolder> holder, statements.FindLock(file->Id));

	if (holder.HasValue())
	{
		holder->Path = file->Path;
	}

	return holder;
}

} // namespace CR

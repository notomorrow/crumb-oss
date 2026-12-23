// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Server/Depot/DepotOpenedRows.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

namespace {

constexpr size_t kMaxPendingDescriptionSize = 64 * 1024;

constexpr StringView kPendingSelect =
	"SELECT p.Id, p.Workspace, w.Name, w.Owner, u.Name, p.Description, p.CreatedTime, "
	"(SELECT COUNT(*) FROM Opened o WHERE o.Workspace = p.Workspace AND o.PendingChange = p.Id) "
	"FROM PendingChanges p JOIN Workspaces w ON w.Id = p.Workspace JOIN Users u ON u.Id = w.Owner ";

DepotPendingChange ReadPendingRow(const Statement& statement)
{
	DepotPendingChange record;
	record.Id = statement.GetId<PendingChangeId>(0);
	record.Workspace = statement.GetId<WorkspaceId>(1);
	record.WorkspaceName = statement.GetText(2);
	record.User = statement.GetId<UserId>(3);
	record.UserName = statement.GetText(4);
	record.Description = statement.GetText(5);
	record.CreatedTime = statement.GetUInt64(6);
	record.NumFiles = statement.GetUInt64(7);

	return record;
}

DepotResult<> CheckPendingDescription(StringView description)
{
	if (description.Size() > kMaxPendingDescriptionSize)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A pending change's description is at most {} bytes", kMaxPendingDescriptionSize);
	}

	return {};
}

DepotResult<Optional<DepotPendingChange>> FindPending(Database& database, WorkspaceId workspace, PendingChangeId change)
{
	CR_TRY_ASSIGN(Statement select, database.Prepare(Format("{}WHERE p.Id = ?1", kPendingSelect).View()));
	CR_TRY(select.BindId(1, change));
	CR_TRY_ASSIGN(const bool found, select.Step());

	if (!found)
	{
		return Optional<DepotPendingChange>();
	}

	DepotPendingChange record = ReadPendingRow(select);

	if (record.Workspace != workspace)
	{
		return CR_MAKE_DEPOT_ERROR(PermissionDenied, "The pending change {} belongs to workspace {}", change, record.WorkspaceName);
	}

	return Optional<DepotPendingChange>(std::move(record));
}

DepotResult<DepotPendingChange> ReadPending(Database& database, WorkspaceId workspace, PendingChangeId change)
{
	CR_TRY_ASSIGN(Optional<DepotPendingChange> record, FindPending(database, workspace, change));

	if (!record.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no pending change {}", change);
	}

	return std::move(*record);
}

} // namespace

DepotResult<DepotCreatedPendingChange> Depot::CreatePendingChange(
	WorkspaceId workspace,
	UserId user,
	StringView description,
	const UUID& create_key)
{
	CR_TRY(CheckPendingDescription(description));
	const bool keyed = create_key != UUID::Invalid();
	const String key_text = keyed ? create_key.ToString() : String();
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(ReadOwnedWorkspace(writer.Get(), workspace, user));
	DepotCreatedPendingChange result;

	if (keyed)
	{
		CR_TRY_ASSIGN(Statement existing, writer->Prepare("SELECT Id, Workspace FROM PendingChanges WHERE CreateKey = ?1"));
		CR_TRY(existing.BindText(1, key_text.View()));
		CR_TRY_ASSIGN(const bool found, existing.Step());

		if (found)
		{
			if (existing.GetId<WorkspaceId>(1) != workspace)
			{
				return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The create key {} was used by another workspace", key_text);
			}

			const PendingChangeId change = existing.GetId<PendingChangeId>(0);
			existing.Reset();
			CR_TRY_ASSIGN(result.Change, ReadPending(writer.Get(), workspace, change));

			return result;
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer->Prepare("INSERT INTO PendingChanges (Workspace, Description, CreatedTime, CreateKey) VALUES (?1, ?2, ?3, ?4)"));
		CR_TRY(insert.BindAll(workspace, description, NowSeconds()));

		if (keyed)
		{
			CR_TRY(insert.BindText(4, key_text.View()));
		}
		else
		{
			CR_TRY(insert.BindNull(4));
		}

		CR_TRY(insert.Run());
	}

	const PendingChangeId change = static_cast<PendingChangeId>(writer->GetLastInsertRowId());
	CR_TRY_ASSIGN(result.Change, ReadPending(writer.Get(), workspace, change));
	result.bCreated = true;
	CR_TRY(transaction.Commit());

	return result;
}

DepotResult<DepotPendingChange> Depot::UpdatePendingChange(
	WorkspaceId workspace,
	UserId user,
	PendingChangeId change,
	StringView description)
{
	CR_TRY(CheckPendingDescription(description));
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY(ReadPending(writer.Get(), workspace, change));

	{
		CR_TRY_ASSIGN(Statement update, writer->Prepare("UPDATE PendingChanges SET Description = ?2 WHERE Id = ?1"));
		CR_TRY(update.BindAll(change, description));
		CR_TRY(update.Run());
	}

	CR_TRY_ASSIGN(DepotPendingChange record, ReadPending(writer.Get(), workspace, change));
	CR_TRY(transaction.Commit());

	return record;
}

DepotResult<bool> Depot::DeletePendingChange(WorkspaceId workspace, UserId user, PendingChangeId change)
{
	if (change == kDefaultPendingChange)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The default pending change always exists and can't be deleted");
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY_ASSIGN(const Optional<DepotPendingChange> found, FindPending(writer.Get(), workspace, change));

	if (!found.HasValue())
	{
		return false;
	}

	const DepotPendingChange& record = *found;

	if (record.NumFiles > 0)
	{
		return CR_MAKE_DEPOT_ERROR(
			InUse,
			"The pending change {} has {} opened files, which must be reverted, reopened elsewhere or submitted first",
			change,
			record.NumFiles);
	}

	{
		CR_TRY_ASSIGN(Statement has_shelf, writer->Prepare("SELECT 1 FROM Shelves WHERE PendingChange = ?1 LIMIT 1"));
		CR_TRY(has_shelf.BindId(1, change));
		CR_TRY_ASSIGN(const bool shelved, has_shelf.Step());

		if (shelved)
		{
			return CR_MAKE_DEPOT_ERROR(
				InUse,
				"The pending change {} has a shelf, which must be deleted first",
				change);
		}
	}

	{
		CR_TRY_ASSIGN(Statement remove, writer->Prepare("DELETE FROM PendingChanges WHERE Id = ?1"));
		CR_TRY(remove.BindId(1, change));
		CR_TRY(remove.Run());
	}

	CR_TRY(transaction.Commit());

	return true;
}

DepotResult<Array<DepotPendingChange>> Depot::ListPendingChanges(Optional<WorkspaceId> workspace, Optional<StreamId> stream)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement select,
		reader->Prepare(Format("{}WHERE (?1 IS NULL OR p.Workspace = ?1) AND (?2 IS NULL OR w.Stream = ?2) "
		                       "ORDER BY w.FoldedName, p.Id",
		                       kPendingSelect)
		                    .View()));

	if (workspace.HasValue())
	{
		CR_TRY(select.BindId(1, *workspace));
	}

	if (stream.HasValue())
	{
		CR_TRY(select.BindId(2, *stream));
	}

	Array<DepotPendingChange> changes;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			return changes;
		}

		changes.PushBack(ReadPendingRow(select));
	}
}

} // namespace CR

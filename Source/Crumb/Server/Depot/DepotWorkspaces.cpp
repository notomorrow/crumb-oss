// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Core/Time.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/WorkspaceView.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

namespace {

constexpr size_t kMaxWorkspaceTextSize = 4096;

constexpr size_t kMaxViewLines = 10'000;

DepotResult<> ValidateSettings(const DepotWorkspaceSettings& settings)
{
	CR_TRY(ValidateName("workspace", settings.Name.View()));

	if (settings.Host.Size() > kMaxWorkspaceTextSize || settings.Root.Size() > kMaxWorkspaceTextSize)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The workspace {} has a host or root that is too long", settings.Name);
	}

	if (settings.View.Size() > kMaxViewLines)
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"The workspace {} has {} view lines, more than the {} allowed",
			settings.Name,
			settings.View.Size(),
			kMaxViewLines);
	}

	WorkspaceView view;

	for (const String& line : settings.View)
	{
		if (line.View().Find('\n') != kInvalidIndex)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A view line of workspace {} holds a line break", settings.Name);
		}

		if (Result<> added = view.AddLine(line.View()); !added.has_value())
		{
			return DepotError(EErrorCode::InvalidArgument, String(added.error().Message()));
		}
	}

	return {};
}

DepotResult<> CheckStreamTakesWorkspace(Database& database, StreamId stream)
{
	CR_TRY_ASSIGN(const DepotStream record, ReadStream(database, stream));

	if (record.State != EStreamState::Open)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "The stream {} is closed", record.Root);
	}

	return {};
}

DepotResult<> CheckWorkspaceNameFree(Database& database, StringView name, StringView folded, WorkspaceId except)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare("SELECT 1 FROM Workspaces WHERE FoldedName = ?1 AND Id != ?2"));
	CR_TRY(statement.BindAll(folded, except));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (found)
	{
		return CR_MAKE_DEPOT_ERROR(AlreadyExists, "A workspace called {} exists", name);
	}

	return {};
}

DepotResult<bool> HasOpenedFiles(Database& database, WorkspaceId workspace)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare("SELECT 1 FROM Opened WHERE Workspace = ?1 LIMIT 1"));
	CR_TRY(statement.BindId(1, workspace));
	CR_TRY_ASSIGN(const bool has_opened, statement.Step());

	return has_opened;
}

DepotResult<bool> HasShelves(Database& database, WorkspaceId workspace)
{
	CR_TRY_ASSIGN(
		Statement statement,
		database.Prepare("SELECT 1 FROM Shelves s JOIN PendingChanges p ON p.Id = s.PendingChange WHERE p.Workspace = ?1 LIMIT 1"));
	CR_TRY(statement.BindId(1, workspace));
	CR_TRY_ASSIGN(const bool has_shelves, statement.Step());

	return has_shelves;
}

} // namespace

DepotResult<DepotWorkspace> Depot::CreateWorkspace(UserId owner, const DepotWorkspaceSettings& settings)
{
	CR_TRY(ValidateSettings(settings));
	const String folded = FoldPathCase(settings.Name.View());
	const String view = JoinViewLines(settings.View);
	const uint64 now = Depot::NowSeconds();

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(CheckWorkspaceNameFree(writer.Get(), settings.Name.View(), folded.View(), WorkspaceId{}));
	CR_TRY(CheckStreamTakesWorkspace(writer.Get(), settings.Stream));

	{
		CR_TRY_ASSIGN(Statement user, writer->Prepare("SELECT 1 FROM Users WHERE Id = ?1"));
		CR_TRY(user.BindId(1, owner));
		CR_TRY_ASSIGN(const bool found, user.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no user {}", owner);
		}
	}

	WorkspaceId workspace = {};

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer->Prepare("INSERT INTO Workspaces "
			                "(Name, FoldedName, Owner, Host, Root, Stream, View, CreatedTime, UpdatedTime) "
			                "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?8)"));
		CR_TRY(insert.BindAll(
			settings.Name.View(),
			folded.View(),
			owner,
			settings.Host.View(),
			settings.Root.View(),
			settings.Stream,
			view.View(),
			now));
		CR_TRY(insert.Run());
		workspace = static_cast<WorkspaceId>(writer->GetLastInsertRowId());
	}

	CR_TRY_ASSIGN(DepotWorkspace record, ReadWorkspace(writer.Get(), workspace));
	CR_TRY(transaction.Commit());

	return record;
}

DepotResult<DepotWorkspace> Depot::UpdateWorkspace(
	WorkspaceId workspace,
	UserId user,
	const DepotWorkspaceSettings& settings)
{
	CR_TRY(ValidateSettings(settings));
	const String folded = FoldPathCase(settings.Name.View());
	const String view = JoinViewLines(settings.View);

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace existing, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY(CheckWorkspaceNameFree(writer.Get(), settings.Name.View(), folded.View(), workspace));

	if (settings.Stream != existing.Settings.Stream)
	{
		CR_TRY(CheckStreamTakesWorkspace(writer.Get(), settings.Stream));
		CR_TRY_ASSIGN(const bool has_opened, HasOpenedFiles(writer.Get(), workspace));

		if (has_opened)
		{
			return CR_MAKE_DEPOT_ERROR(
				InUse,
				"The workspace {} can't change stream while it has opened files",
				existing.Settings.Name);
		}

		CR_TRY_ASSIGN(const bool has_shelves, HasShelves(writer.Get(), workspace));

		if (has_shelves)
		{
			return CR_MAKE_DEPOT_ERROR(
				InUse,
				"The workspace {} can't change stream while it has shelves",
				existing.Settings.Name);
		}
	}

	const uint64 now = Depot::NowSeconds();

	{
		CR_TRY_ASSIGN(
			Statement update,
			writer->Prepare("UPDATE Workspaces SET Name = ?2, FoldedName = ?3, Host = ?4, Root = ?5, Stream = ?6, "
			                "View = ?7, UpdatedTime = ?8 WHERE Id = ?1"));
		CR_TRY(update.BindAll(
			workspace,
			settings.Name.View(),
			folded.View(),
			settings.Host.View(),
			settings.Root.View(),
			settings.Stream,
			view.View(),
			now));
		CR_TRY(update.Run());
	}

	CR_TRY_ASSIGN(DepotWorkspace record, ReadWorkspace(writer.Get(), workspace));
	CR_TRY(transaction.Commit());

	return record;
}

DepotResult<uint32> Depot::DeleteWorkspace(WorkspaceId workspace, UserId user, bool force)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	uint32 opened_count = 0;

	{
		CR_TRY_ASSIGN(Statement count, writer->Prepare("SELECT COUNT(*) FROM Opened WHERE Workspace = ?1"));
		CR_TRY(count.BindId(1, workspace));
		CR_TRY_ASSIGN(const bool has_row, count.Step());
		opened_count = has_row ? static_cast<uint32>(count.GetInt64(0)) : 0;
	}

	if (opened_count > 0 && !force)
	{
		return CR_MAKE_DEPOT_ERROR(
			InUse,
			"The workspace {} has opened files, which must be reverted or submitted first",
			record.Settings.Name);
	}

	if (!force)
	{
		CR_TRY_ASSIGN(const bool has_shelves, HasShelves(writer.Get(), workspace));

		if (has_shelves)
		{
			return CR_MAKE_DEPOT_ERROR(
				InUse,
				"The workspace {} has shelves, which must be deleted first",
				record.Settings.Name);
		}
	}

	{
		CR_TRY_ASSIGN(Statement remove, writer->Prepare("DELETE FROM Workspaces WHERE Id = ?1"));
		CR_TRY(remove.BindId(1, workspace));
		CR_TRY(remove.Run());
	}

	CR_TRY(transaction.Commit());

	return opened_count;
}

DepotResult<DepotWorkspace> Depot::FindWorkspace(StringView name)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Statement statement, reader->Prepare(Format("{}WHERE w.FoldedName = ?1", kWorkspaceSelect).View()));
	CR_TRY(statement.BindText(1, FoldPathCase(name).View()));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no workspace called {}", name);
	}

	return ReadWorkspaceRow(statement);
}

DepotResult<DepotWorkspace> Depot::GetWorkspace(WorkspaceId workspace)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();

	return ReadWorkspace(reader.Get(), workspace);
}

DepotResult<DepotWorkspace> Depot::GetOwnedWorkspace(WorkspaceId workspace, UserId user)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();

	return ReadOwnedWorkspace(reader.Get(), workspace, user);
}

DepotResult<Array<DepotWorkspace>> Depot::ListWorkspaces(Optional<UserId> owner)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare(Format("{}WHERE ?1 IS NULL OR w.Owner = ?1 ORDER BY w.FoldedName", kWorkspaceSelect).View()));

	if (owner.HasValue())
	{
		CR_TRY(statement.BindId(1, *owner));
	}

	Array<DepotWorkspace> workspaces;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		workspaces.PushBack(ReadWorkspaceRow(statement));
	}

	return workspaces;
}

} // namespace CR

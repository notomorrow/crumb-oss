// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotOpenedRows.hpp>
#include <Crumb/Server/Depot/DepotOpener.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

DepotResult<Array<DepotOpenedFile>> Depot::RevertFiles(WorkspaceId workspace, UserId user, Span<const PathPattern> patterns)
{
	CR_TRY_ASSIGN(const Array<DepotRevertedFile> reverted, RevertOpened(workspace, user, patterns));
	Array<DepotOpenedFile> files;
	files.Reserve(reverted.Size());

	for (const DepotRevertedFile& file : reverted)
	{
		files.PushBack(file.File);
	}

	return files;
}

DepotResult<Array<DepotRevertedFile>> Depot::RevertOpened(
	WorkspaceId workspace,
	UserId user,
	Span<const PathPattern> patterns,
	Optional<PendingChangeId> only_change)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY_ASSIGN(const Array<String> folded_paths, FindOpenedPaths(writer.Get(), workspace, patterns, only_change));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));
	CR_TRY_ASSIGN(Array<DepotRevertedFile> reverted, RevertOpenedRows(statements, workspace, folded_paths));
	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return reverted;
}

DepotResult<> Depot::ForEachOpened(WorkspaceId workspace, DepotOpenedFileCallback on_file)
{
	Array<DepotOpenedFile> page;
	String last_folded;
	bool first_page = true;
	const String sql = Format("{}WHERE o.Workspace = ?1 AND o.FoldedPath > ?2 ORDER BY o.FoldedPath LIMIT ?3", kOpenedSelect);

	while (true)
	{
		page.Clear();

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();

			if (first_page)
			{
				CR_TRY(ReadWorkspace(reader.Get(), workspace));
			}

			CR_TRY_ASSIGN(Statement select, reader->Prepare(sql.View()));
			CR_TRY(select.BindAll(workspace, last_folded.View(), kListPageSize));

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, select.Step());

				if (!has_row)
				{
					break;
				}

				ReadOpenedRow(select, page.EmplaceBack());
				last_folded = select.GetText(kOpenedFoldedPathColumn);
			}
		}

		for (const DepotOpenedFile& file : page)
		{
			CR_TRY(on_file(file));
		}

		if (page.Size() < kListPageSize)
		{
			return {};
		}

		first_page = false;
	}
}

DepotResult<> Depot::ForEachStreamOpened(StreamId stream, DepotStreamOpenedCallback on_file)
{
	Array<DepotStreamOpenedFile> page;
	String last_folded;
	String last_workspace;
	const String sql = Format(
		"{}WHERE ow.Stream = ?1 AND (o.FoldedPath > ?2 OR (o.FoldedPath = ?2 AND ow.FoldedName > ?3)) "
		"ORDER BY o.FoldedPath, ow.FoldedName LIMIT ?4",
		kStreamOpenedSelect);

	while (true)
	{
		page.Clear();

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();
			CR_TRY_ASSIGN(Statement select, reader->Prepare(sql.View()));
			CR_TRY(select.BindAll(stream, last_folded.View(), last_workspace.View(), kListPageSize));

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, select.Step());

				if (!has_row)
				{
					break;
				}

				DepotStreamOpenedFile& entry = page.EmplaceBack();
				ReadOpenedRow(select, entry.File);
				entry.Workspace = select.GetId<WorkspaceId>(kStreamOpenedWorkspaceIdColumn);
				entry.WorkspaceName = select.GetText(kStreamOpenedWorkspaceNameColumn);
				entry.OwnerName = select.GetText(kStreamOpenedOwnerNameColumn);
				last_folded = select.GetText(kOpenedFoldedPathColumn);
				last_workspace = select.GetText(kStreamOpenedFoldedWorkspaceColumn);
			}
		}

		for (const DepotStreamOpenedFile& entry : page)
		{
			CR_TRY(on_file(entry));
		}

		if (page.Size() < kListPageSize)
		{
			return {};
		}
	}
}

DepotResult<Array<DepotOpenedFile>> Depot::ReopenFiles(
	WorkspaceId workspace,
	UserId user,
	Span<const PathPattern> patterns,
	Optional<PendingChangeId> change,
	Optional<FileType> type)
{
	if (type.HasValue())
	{
		CR_TRY(ValidateFileType(*type));
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));

	if (change.HasValue())
	{
		CR_TRY(CheckPendingChange(writer.Get(), workspace, *change));
	}

	CR_TRY_ASSIGN(Array<String> folded_paths, FindOpenedPaths(writer.Get(), workspace, patterns, {}));
	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(writer.Get()));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));
	DepotRefusals refusals;
	DepotOpener opener(statements, record, newest, refusals);
	Array<DepotOpenedFile> reopened;
	HashSet<String> matched_paths;

	for (const String& folded : folded_paths)
	{
		matched_paths.Insert(folded);
	}

	Array<String> answered;
	HashSet<String> done;

	auto apply_type = [&](DepotOpenedRow& target, DepotOpenedFile& out_refused) -> DepotResult<bool> {
		if (!type.HasValue() || IsRemovingAction(target.File.Action) || *type == target.File.Type)
		{
			return true;
		}

		if (type->HasFlag(EFileTypeFlags::Exclusive) && target.LockFile != FileId{})
		{
			const String holder_folded = GetBaseHolderPath(target);
			CR_TRY_ASSIGN(const Optional<DepotOpenedRow> holder, statements.FindOpened(workspace, holder_folded.View()));
			CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(record.Settings.Stream, holder_folded.View()));

			if (holder.HasValue() && file.HasValue())
			{
				out_refused = target.File;
				out_refused.Type = *type;
				CR_TRY_ASSIGN(const bool locked, opener.LockForOpen(*file, holder->File.BaseChange, *type, out_refused));

				if (!locked)
				{
					return false;
				}
			}
		}

		target.File.Type = *type;

		return true;
	};

	for (size_t index = 0; index < folded_paths.Size(); ++index)
	{
		const String folded = folded_paths[index];

		if (done.Contains(folded))
		{
			continue;
		}

		CR_TRY_ASSIGN(Optional<DepotOpenedRow> row, statements.FindOpened(workspace, folded.View()));

		if (!row.HasValue())
		{
			continue;
		}

		DepotOpenedFile refused;
		CR_TRY_ASSIGN(const bool primary_ok, apply_type(*row, refused));

		if (!primary_ok)
		{
			done.Insert(folded);
			reopened.PushBack(std::move(refused));
			answered.EmplaceBack();

			continue;
		}

		Array<DepotOpenedRow> rows;
		rows.PushBack(std::move(*row));

		if (change.HasValue())
		{
			const DepotOpenedFile& named = rows[0].File;
			String partner;

			if (named.Action == EFileAction::MoveAdd && !IsCaseOnlyMove(rows[0]))
			{
				partner = FoldPathCase(named.MoveSource.View());
			}
			else if (named.Action == EFileAction::MoveDelete && !named.MoveTarget.IsEmpty())
			{
				partner = FoldPathCase(named.MoveTarget.View());
			}

			if (!partner.IsEmpty() && !done.Contains(partner))
			{
				CR_TRY_ASSIGN(Optional<DepotOpenedRow> other, statements.FindOpened(workspace, partner.View()));

				if (other.HasValue())
				{
					if (matched_paths.Contains(partner))
					{
						DepotOpenedFile partner_refused;
						CR_TRY_ASSIGN(const bool partner_ok, apply_type(*other, partner_refused));

						if (!partner_ok)
						{
							done.Insert(folded);
							done.Insert(partner);
							reopened.PushBack(std::move(partner_refused));
							answered.EmplaceBack();

							continue;
						}
					}

					rows.PushBack(std::move(*other));
				}
			}
		}

		for (DepotOpenedRow& changed : rows)
		{
			if (change.HasValue())
			{
				changed.File.Change = *change;
			}

			CR_TRY(statements.UpdateOpened(workspace, changed));

			if (done.Insert(changed.Folded))
			{
				reopened.PushBack(changed.File);
				answered.PushBack(changed.Folded);
			}
		}
	}

	if (!refusals.IsEmpty())
	{
		return refusals.MakeError("reopened");
	}

	for (size_t index = 0; index < reopened.Size(); ++index)
	{
		if (reopened[index].IsRefused())
		{
			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotOpenedRow> now, statements.FindOpened(workspace, answered[index].View()));

		if (now.HasValue())
		{
			reopened[index] = now->File;
		}
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return reopened;
}

} // namespace CR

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
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

namespace {

struct ResolveRows
{
	DepotOpenedRow Holder;
	Optional<DepotOpenedRow> Partner;
};

DepotResult<Optional<ResolveRows>> FindResolveRows(DepotOpenedStatements& statements, WorkspaceId workspace, DepotOpenedRow row)
{
	ResolveRows rows;
	const String holder_folded = GetBaseHolderPath(row);

	if (holder_folded == row.Folded)
	{
		if (row.File.Action == EFileAction::MoveDelete && !row.File.MoveTarget.IsEmpty())
		{
			CR_TRY_ASSIGN(rows.Partner, statements.FindOpened(workspace, FoldPathCase(row.File.MoveTarget.View()).View()));
		}

		rows.Holder = std::move(row);

		return Optional<ResolveRows>(std::move(rows));
	}

	CR_TRY_ASSIGN(Optional<DepotOpenedRow> holder, statements.FindOpened(workspace, holder_folded.View()));

	if (!holder.HasValue())
	{
		return Optional<ResolveRows>();
	}

	rows.Holder = std::move(*holder);
	rows.Partner = std::move(row);

	return Optional<ResolveRows>(std::move(rows));
}

DepotResult<> WriteResolveRows(DepotOpenedStatements& statements, WorkspaceId workspace, ResolveRows& rows, bool needs_resolve)
{
	rows.Holder.File.bNeedsResolve = needs_resolve;
	CR_TRY(statements.UpdateOpened(workspace, rows.Holder));

	if (rows.Partner.HasValue())
	{
		rows.Partner->File.bNeedsResolve = needs_resolve;
		CR_TRY(statements.UpdateOpened(workspace, *rows.Partner));
	}

	return {};
}

} // namespace

DepotResult<Array<DepotOpenedFile>> Depot::MarkNeedsResolve(
	WorkspaceId workspace,
	UserId user,
	Span<const String> paths,
	ChangeId have_change)
{
	Array<DepotScheduleResolveEntry> entries;
	entries.Reserve(paths.Size());

	for (const String& path : paths)
	{
		entries.PushBack(DepotScheduleResolveEntry{path, have_change});
	}

	return MarkNeedsResolve(workspace, user, entries);
}

DepotResult<Array<DepotOpenedFile>> Depot::MarkNeedsResolve(
	WorkspaceId workspace,
	UserId user,
	Span<const DepotScheduleResolveEntry> entries)
{
	Array<String> folded_paths;
	folded_paths.Reserve(entries.Size());

	for (const DepotScheduleResolveEntry& entry : entries)
	{
		CR_TRY_ASSIGN(String folded, ValidateAndFoldPath(entry.Path.View()));
		folded_paths.PushBack(std::move(folded));
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(writer.Get()));

	for (const DepotScheduleResolveEntry& entry : entries)
	{
		if (entry.HaveChange > newest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", entry.HaveChange, newest);
		}
	}

	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));
	Array<String> answered;

	for (size_t index = 0; index < entries.Size(); ++index)
	{
		const String& folded = folded_paths[index];
		const ChangeId have_change = entries[index].HaveChange;
		CR_TRY_ASSIGN(Optional<DepotOpenedRow> row, statements.FindOpened(workspace, folded.View()));

		if (!row.HasValue())
		{
			continue;
		}

		answered.PushBack(folded);

		if (row->File.Action == EFileAction::Add)
		{
			continue;
		}

		CR_TRY_ASSIGN(Optional<ResolveRows> rows, FindResolveRows(statements, workspace, std::move(*row)));

		if (!rows.HasValue() || rows->Holder.File.bNeedsResolve)
		{
			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(record.Settings.Stream, rows->Holder.Folded.View()));

		if (!file.HasValue())
		{
			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotRevisionRow> theirs, statements.FindRevisionAt(file->Id, have_change));

		if (theirs.HasValue() && theirs->Change > rows->Holder.File.BaseChange)
		{
			CR_TRY(WriteResolveRows(statements, workspace, *rows, true));
		}
	}

	Array<DepotOpenedFile> files;
	files.Reserve(answered.Size());

	for (const String& folded : answered)
	{
		CR_TRY_ASSIGN(const Optional<DepotOpenedRow> now, statements.FindOpened(workspace, folded.View()));

		if (now.HasValue())
		{
			files.PushBack(now->File);
		}
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return files;
}

DepotResult<DepotOpenedFile> Depot::RecordResolve(
	WorkspaceId workspace,
	UserId user,
	StringView path,
	ChangeId new_base,
	EDepotResolveHow how)
{
	DepotResolveEntry entry;
	entry.Path = path;
	entry.NewBase = new_base;
	entry.How = how;
	CR_TRY_ASSIGN(Array<DepotOpenedFile> files, RecordResolves(workspace, user, Span<const DepotResolveEntry>(&entry, 1)));

	return std::move(files[0]);
}

DepotResult<Array<DepotOpenedFile>> Depot::RecordResolves(
	WorkspaceId workspace,
	UserId user,
	Span<const DepotResolveEntry> entries)
{
	Array<String> folded_paths;
	folded_paths.Reserve(entries.Size());

	for (const DepotResolveEntry& entry : entries)
	{
		CR_TRY_ASSIGN(String folded, ValidateAndFoldPath(entry.Path.View()));
		folded_paths.PushBack(std::move(folded));

		if (entry.How == EDepotResolveHow::None || !GetEnum<EDepotResolveHow>().Contains(entry.How))
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "{} names no way it was resolved", entry.Path);
		}
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(writer.Get()));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));
	CR_TRY_ASSIGN(
		Statement how_update,
		writer->Prepare("UPDATE Opened SET ResolvedHow = ?3 WHERE Workspace = ?1 AND FoldedPath = ?2"));

	for (size_t index = 0; index < entries.Size(); ++index)
	{
		const DepotResolveEntry& entry = entries[index];
		const StringView path = entry.Path.View();
		CR_TRY_ASSIGN(Optional<DepotOpenedRow> row, statements.FindOpened(workspace, folded_paths[index].View()));

		if (!row.HasValue())
		{
			return CR_MAKE_DEPOT_ERROR(NotOpened, "{} isn't opened in the workspace, so it has nothing to resolve", path)
			    .WithPaths(Array<String>(1, entry.Path));
		}

		if (row->File.Action == EFileAction::Add)
		{
			if (!row->File.bNeedsResolve || entry.NewBase != row->File.BaseChange)
			{
				return CR_MAKE_DEPOT_ERROR(InvalidArgument, "{} is opened for add and has no base to resolve against", path);
			}

			row->File.bNeedsResolve = false;
			CR_TRY(statements.UpdateOpened(workspace, *row));
			how_update.Reset();
			CR_TRY(how_update.BindAll(workspace, row->Folded.View(), static_cast<int64>(entry.How)));
			CR_TRY(how_update.Run());
			continue;
		}

		if (entry.NewBase == ChangeId{} || entry.NewBase > newest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "{} can't be resolved to change {}, the newest being {}", path, entry.NewBase, newest);
		}

		CR_TRY_ASSIGN(Optional<ResolveRows> rows, FindResolveRows(statements, workspace, std::move(*row)));

		if (!rows.HasValue())
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "{} is half of a move whose other half isn't opened", path);
		}

		CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(record.Settings.Stream, rows->Holder.Folded.View()));

		if (!file.HasValue())
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "{} isn't in the stream", rows->Holder.File.Path);
		}

		CR_TRY_ASSIGN(const Optional<DepotRevisionRow> revision, statements.FindRevisionAt(file->Id, entry.NewBase));
		const ChangeId old_base = rows->Holder.File.BaseChange;

		if (!revision.HasValue() || revision->Change < old_base)
		{
			return CR_MAKE_DEPOT_ERROR(
				InvalidArgument,
				"{} can't be resolved to change {}, which has no revision at or after its base, change {}",
				path,
				entry.NewBase,
				old_base);
		}

		if (IsRemovingAction(revision->Action))
		{
			return CR_MAKE_DEPOT_ERROR(
				InvalidArgument,
				"{} was deleted at change {}, so there is nothing to resolve against: revert it, or revert and add it again",
				path,
				revision->Change);
		}

		rows->Holder.File.BaseChange = revision->Change;
		CR_TRY(WriteResolveRows(statements, workspace, *rows, false));
		how_update.Reset();
		CR_TRY(how_update.BindAll(workspace, rows->Holder.Folded.View(), static_cast<int64>(entry.How)));
		CR_TRY(how_update.Run());
	}

	Array<DepotOpenedFile> files;
	files.Reserve(entries.Size());

	for (const String& folded : folded_paths)
	{
		CR_TRY_ASSIGN(const Optional<DepotOpenedRow> now, statements.FindOpened(workspace, folded.View()));

		if (!now.HasValue())
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "A file was resolved but can't be found opened");
		}

		files.PushBack(now->File);
	}

	statements = DepotOpenedStatements();
	how_update = Statement();
	CR_TRY(transaction.Commit());

	return files;
}

} // namespace CR

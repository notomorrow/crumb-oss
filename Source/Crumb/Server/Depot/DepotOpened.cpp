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

namespace {

struct OpenAnswer
{
	DepotOpenedFile File;
	String Folded;
	bool bNew = false;
};

DepotResult<> ReadBack(DepotOpenedStatements& statements, WorkspaceId workspace, StringView folded, DepotOpenedFile& out_file)
{
	CR_TRY_ASSIGN(const Optional<DepotOpenedRow> row, statements.FindOpened(workspace, folded));

	if (!row.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "{} was opened but can't be found opened", out_file.Path);
	}

	out_file = row->File;

	return {};
}

DepotResult<Array<OpenAnswer>> RunOpen(
	DatabasePool& pool,
	WorkspaceId workspace,
	UserId user,
	PendingChangeId change,
	EFileAction action,
	Span<const DepotOpenFile> files)
{
	if (action != EFileAction::Add && action != EFileAction::Edit && action != EFileAction::Delete)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Files open for Add, Edit or Delete here, not {}; a move opens both halves with MoveFiles", action);
	}

	Array<String> folded_paths;
	folded_paths.Reserve(files.Size());
	bool needs_type_map = false;

	for (const DepotOpenFile& file : files)
	{
		CR_TRY(ValidateFileType(file.Type));
		CR_TRY_ASSIGN(String folded, ValidateAndFoldPath(file.Path.View()));
		folded_paths.PushBack(std::move(folded));
		needs_type_map = needs_type_map || (action == EFileAction::Add && !file.bTypeFromUser);
	}

	TypeMap type_map;

	if (needs_type_map)
	{
		DatabasePool::ReaderAccess reader = pool.AcquireReader();
		CR_TRY_ASSIGN(type_map, ReadTypeMap(reader.Get()));
	}

	DatabasePool::WriterAccess writer = pool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY(CheckStreamOpen(writer.Get(), record.Settings.Stream));
	CR_TRY(CheckPendingChange(writer.Get(), workspace, change));
	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(writer.Get()));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));

	DepotRefusals refusals;
	DepotOpener opener(statements, record, newest, refusals);
	Array<OpenAnswer> answers;
	answers.Reserve(files.Size());

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotOpenFile& file = files[index];
		const StringView path = file.Path.View();
		const StringView folded = folded_paths[index].View();
		CR_TRY_ASSIGN(Optional<DepotOpenedRow> existing, statements.FindOpened(workspace, folded));

		if (existing.HasValue())
		{
			DepotOpenedFile& opened = existing->File;
			const bool editable = action == EFileAction::Edit &&
			                      (opened.Action == EFileAction::Add || opened.Action == EFileAction::MoveAdd);

			if (opened.Action != action && !editable)
			{
				refusals.Add(EErrorCode::InvalidArgument, path, Format("{}, so revert it first", DescribeOpened(opened)));

				continue;
			}

			if (opened.Change != change)
			{
				refusals.Add(EErrorCode::InvalidArgument, path, Format("{}, so reopen it into {} instead", DescribeOpened(opened), change));

				continue;
			}

			if (action == EFileAction::Add)
			{
				if (opened.Path.View() != path)
				{
					refusals.Add(EErrorCode::AlreadyExists, path, Format("{} differs only in case from {}, opened for add", path, opened.Path));

					continue;
				}

				if (file.bTypeFromUser && file.Type != opened.Type)
				{
					opened.Type = file.Type;
					CR_TRY(statements.UpdateOpened(workspace, *existing));
				}
			}

			OpenAnswer& answer = answers.EmplaceBack();
			answer.File = existing->File;
			answer.Folded = folded;

			continue;
		}

		DepotOpenedRow row;
		row.Folded = folded;
		row.File.Change = change;
		row.File.Action = action;

		if (action == EFileAction::Add)
		{
			CR_TRY_ASSIGN(const Optional<ChangeId> base, opener.CheckAddTarget(path, folded));

			if (!base.HasValue())
			{
				continue;
			}

			row.File.Path = file.Path;
			row.File.BaseChange = *base;
			row.File.Type = ResolveAddType(type_map, record.StreamRoot.View(), path, file.Type, file.bTypeFromUser);
		}
		else
		{
			CR_TRY_ASSIGN(const Optional<DepotExistingFile> found, opener.FindExisting(path, folded, file.HaveChange));

			if (!found.HasValue())
			{
				continue;
			}

			const FileType head_type = found->File.IsLive() ? found->File.HeadType : found->Revision.Type;
			row.File.Path = found->File.Path;
			row.File.BaseChange = found->Revision.Change;
			row.File.Type = action == EFileAction::Edit && file.bTypeFromUser ? file.Type : head_type;
			row.File.HeadChange = found->File.IsLive() ? found->File.HeadChange : ChangeId{};
			row.LockFile = found->File.Id;
			CR_TRY_ASSIGN(const bool may_open, opener.LockForOpen(found->File, row.File.BaseChange, row.File.Type, row.File));

			if (!may_open)
			{
				OpenAnswer& answer = answers.EmplaceBack();
				answer.File = row.File;

				continue;
			}
		}

		CR_TRY(statements.InsertOpened(workspace, row));
		OpenAnswer& answer = answers.EmplaceBack();
		answer.File = std::move(row.File);
		answer.Folded = folded;
		answer.bNew = true;
	}

	if (!refusals.IsEmpty())
	{
		return refusals.MakeError(Format("opened for {}", action).View());
	}

	for (OpenAnswer& answer : answers)
	{
		const bool known = answer.bNew && answer.File.Action == EFileAction::Add;

		if (!answer.File.IsRefused() && !known)
		{
			CR_TRY(ReadBack(statements, workspace, answer.Folded.View(), answer.File));
		}
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return answers;
}

DepotResult<> CheckMovesNamedOnce(Span<const DepotMoveFile> moves, Span<const String> sources, Span<const String> targets)
{
	HashSet<String> seen;

	for (size_t index = 0; index < moves.Size(); ++index)
	{
		const bool case_only = sources[index] == targets[index];

		if (!seen.Insert(sources[index]) || (!case_only && !seen.Insert(targets[index])))
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The request names {} or {} twice", moves[index].Source, moves[index].Target);
		}
	}

	return {};
}

} // namespace

DepotResult<Array<DepotOpenedFile>> Depot::OpenForAdd(WorkspaceId workspace, UserId user, Span<const DepotAddFile> files)
{
	Array<DepotOpenFile> opens;
	opens.Reserve(files.Size());

	for (const DepotAddFile& file : files)
	{
		DepotOpenFile& open = opens.EmplaceBack();
		open.Path = file.Path;
		open.Type = file.Type;
		open.bTypeFromUser = true;
	}

	CR_TRY_ASSIGN(Array<OpenAnswer> answers, RunOpen(mPool, workspace, user, kDefaultPendingChange, EFileAction::Add, opens));
	Array<DepotOpenedFile> added;

	for (OpenAnswer& answer : answers)
	{
		if (answer.bNew)
		{
			added.PushBack(std::move(answer.File));
		}
	}

	return added;
}

DepotResult<Array<DepotOpenedFile>> Depot::OpenFiles(
	WorkspaceId workspace,
	UserId user,
	PendingChangeId change,
	EFileAction action,
	Span<const DepotOpenFile> files)
{
	CR_TRY_ASSIGN(Array<OpenAnswer> answers, RunOpen(mPool, workspace, user, change, action, files));
	Array<DepotOpenedFile> opened;
	opened.Reserve(answers.Size());

	for (OpenAnswer& answer : answers)
	{
		opened.PushBack(std::move(answer.File));
	}

	return opened;
}

DepotResult<Array<DepotMovedFile>> Depot::MoveFiles(
	WorkspaceId workspace,
	UserId user,
	PendingChangeId change,
	Span<const DepotMoveFile> moves)
{
	Array<String> sources;
	Array<String> targets;
	sources.Reserve(moves.Size());
	targets.Reserve(moves.Size());

	for (const DepotMoveFile& move : moves)
	{
		CR_TRY(ValidateFileType(move.Type));
		CR_TRY_ASSIGN(String source, ValidateAndFoldPath(move.Source.View()));
		CR_TRY_ASSIGN(String target, ValidateAndFoldPath(move.Target.View()));
		sources.PushBack(std::move(source));
		targets.PushBack(std::move(target));
	}

	CR_TRY(CheckMovesNamedOnce(moves, sources, targets));

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const DepotWorkspace record, ReadOwnedWorkspace(writer.Get(), workspace, user));
	CR_TRY(CheckStreamOpen(writer.Get(), record.Settings.Stream));
	CR_TRY(CheckPendingChange(writer.Get(), workspace, change));
	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(writer.Get()));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(writer.Get()));

	DepotRefusals refusals;
	DepotOpener opener(statements, record, newest, refusals);
	Array<DepotMovedFile> moved;
	Array<String> target_folded_paths;
	Array<String> source_folded_paths;
	moved.Reserve(moves.Size());

	auto answer = [&](StringView target_folded, StringView source_folded) {
		target_folded_paths.EmplaceBack(target_folded);
		source_folded_paths.EmplaceBack(source_folded);
		DepotMovedFile& result = moved.EmplaceBack();
		result.bSourceOpened = !source_folded.IsEmpty();
	};

	for (size_t index = 0; index < moves.Size(); ++index)
	{
		const DepotMoveFile& move = moves[index];
		const StringView source = move.Source.View();
		const StringView target = move.Target.View();
		const StringView source_folded = sources[index].View();
		const StringView target_folded = targets[index].View();
		const bool case_only = source_folded == target_folded;

		if (case_only && source == target)
		{
			refusals.Add(EErrorCode::InvalidArgument, source, Format("{} can't move to itself", source));

			continue;
		}

		CR_TRY_ASSIGN(Optional<DepotOpenedRow> source_row, statements.FindOpened(workspace, source_folded));
		Optional<DepotOpenedRow> target_row;

		if (!case_only)
		{
			CR_TRY_ASSIGN(target_row, statements.FindOpened(workspace, target_folded));
		}

		if (source_row.HasValue())
		{
			DepotOpenedRow& row = *source_row;
			const EFileAction action = row.File.Action;

			if (row.File.Change != change)
			{
				refusals.Add(EErrorCode::InvalidArgument, source, Format("{}, so move it there or reopen it first", DescribeOpened(row.File)));

				continue;
			}

			if (action == EFileAction::MoveDelete && target_row.HasValue() && FoldPathCase(row.File.MoveTarget.View()) == target_folded)
			{
				answer(target_folded, source_folded);

				continue;
			}

			if (action != EFileAction::Add && action != EFileAction::Edit && action != EFileAction::MoveAdd)
			{
				refusals.Add(EErrorCode::InvalidArgument, source, Format("{}, so it can't be moved", DescribeOpened(row.File)));

				continue;
			}

			if (action == EFileAction::MoveAdd)
			{
				const String original_folded = FoldPathCase(row.File.MoveSource.View());
				const bool back = original_folded == row.Folded ? target == row.File.MoveSource.View() : target_folded == original_folded.View();

				if (back)
				{
					refusals.Add(EErrorCode::InvalidArgument, target, Format("{} would move back onto {}, so revert the move instead", source, row.File.MoveSource));

					continue;
				}
			}

			if (!case_only && target_row.HasValue())
			{
				refusals.Add(EErrorCode::AlreadyExists, target, Format("{}, so nothing can move there", DescribeOpened(target_row->File)));

				continue;
			}

			Optional<ChangeId> target_base;

			if (!case_only)
			{
				CR_TRY_ASSIGN(target_base, opener.CheckAddTarget(target, target_folded));

				if (!target_base.HasValue())
				{
					continue;
				}
			}

			if (action == EFileAction::Add)
			{
				DepotOpenedRow added = row;
				added.Folded = target_folded;
				added.File.Path = move.Target;
				added.File.BaseChange = case_only ? row.File.BaseChange : *target_base;

				if (move.bTypeFromUser)
				{
					added.File.Type = move.Type;
				}

				if (case_only)
				{
					CR_TRY(statements.UpdateOpened(workspace, added));
				}
				else
				{
					CR_TRY(statements.DeleteOpened(workspace, source_folded));
					CR_TRY(statements.InsertOpened(workspace, added));
				}

				answer(target_folded, StringView());

				continue;
			}

			if (action == EFileAction::MoveAdd)
			{
				const String original = row.File.MoveSource;
				const String original_folded = FoldPathCase(original.View());
				const bool was_case_only = original_folded == row.Folded;
				const FileType target_type = move.bTypeFromUser ? move.Type : row.File.Type;

				if (move.bTypeFromUser && target_type.HasFlag(EFileTypeFlags::Exclusive) && row.LockFile != FileId{})
				{
					const String holder_folded = GetBaseHolderPath(row);
					CR_TRY_ASSIGN(const Optional<DepotOpenedRow> holder, statements.FindOpened(workspace, holder_folded.View()));
					CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(record.Settings.Stream, holder_folded.View()));

					if (holder.HasValue() && file.HasValue())
					{
						DepotOpenedFile refused = row.File;
						refused.Path = move.Target;
						refused.Type = target_type;
						CR_TRY_ASSIGN(const bool locked, opener.LockForOpen(*file, holder->File.BaseChange, target_type, refused));

						if (!locked)
						{
							DepotMovedFile& out = moved.EmplaceBack();
							out.Target = std::move(refused);
							target_folded_paths.EmplaceBack();
							source_folded_paths.EmplaceBack();

							continue;
						}
					}
				}

				if (case_only)
				{
					row.File.Path = move.Target;
					row.File.Type = target_type;
					CR_TRY(statements.UpdateOpened(workspace, row));

					if (!was_case_only)
					{
						CR_TRY_ASSIGN(Optional<DepotOpenedRow> partner, statements.FindOpened(workspace, original_folded.View()));

						if (partner.HasValue())
						{
							partner->File.MoveTarget = move.Target;
							CR_TRY(statements.UpdateOpened(workspace, *partner));
						}

						answer(target_folded, original_folded.View());
					}
					else
					{
						answer(target_folded, StringView());
					}

					continue;
				}

				DepotOpenedRow added = row;
				added.Folded = target_folded;
				added.File.Path = move.Target;
				added.File.BaseChange = *target_base;
				added.File.bNeedsResolve = false;
				added.File.Type = target_type;

				if (was_case_only)
				{
					added.File.bNeedsResolve = row.File.bNeedsResolve;
					row.File.Path = original;
					row.File.Action = EFileAction::MoveDelete;
					row.File.MoveSource = String();
					row.File.MoveTarget = move.Target;
					CR_TRY(statements.UpdateOpened(workspace, row));
				}
				else
				{
					CR_TRY(statements.DeleteOpened(workspace, source_folded));
					CR_TRY_ASSIGN(Optional<DepotOpenedRow> partner, statements.FindOpened(workspace, original_folded.View()));

					if (partner.HasValue())
					{
						added.File.bNeedsResolve = partner->File.bNeedsResolve;
						partner->File.MoveTarget = move.Target;
						CR_TRY(statements.UpdateOpened(workspace, *partner));
					}
				}

				CR_TRY(statements.InsertOpened(workspace, added));
				answer(target_folded, original_folded.View());

				continue;
			}

			const FileType target_type = move.bTypeFromUser ? move.Type : row.File.Type;

			if (move.bTypeFromUser && target_type.HasFlag(EFileTypeFlags::Exclusive) && row.LockFile != FileId{})
			{
				CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(record.Settings.Stream, row.Folded.View()));

				if (file.HasValue())
				{
					DepotOpenedFile refused = row.File;
					refused.Path = move.Target;
					refused.Type = target_type;
					CR_TRY_ASSIGN(const bool locked, opener.LockForOpen(*file, row.File.BaseChange, target_type, refused));

					if (!locked)
					{
						DepotMovedFile& out = moved.EmplaceBack();
						out.Target = std::move(refused);
						target_folded_paths.EmplaceBack();
						source_folded_paths.EmplaceBack();

						continue;
					}
				}
			}

			if (case_only)
			{
				row.File.Action = EFileAction::MoveAdd;
				row.File.MoveSource = row.File.Path;
				row.File.Path = move.Target;
				row.File.Type = target_type;
				CR_TRY(statements.UpdateOpened(workspace, row));
				answer(target_folded, StringView());

				continue;
			}

			DepotOpenedRow added;
			added.Folded = target_folded;
			added.LockFile = row.LockFile;
			added.File.Path = move.Target;
			added.File.Change = change;
			added.File.Action = EFileAction::MoveAdd;
			added.File.BaseChange = *target_base;
			added.File.Type = target_type;
			added.File.MoveSource = row.File.Path;
			added.File.bNeedsResolve = row.File.bNeedsResolve;
			row.File.Action = EFileAction::MoveDelete;
			row.File.MoveTarget = move.Target;
			CR_TRY(statements.UpdateOpened(workspace, row));
			CR_TRY(statements.InsertOpened(workspace, added));
			answer(target_folded, source_folded);

			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotFileRow> source_file, statements.FindFile(record.Settings.Stream, source_folded));

		if (!source_file.HasValue() && target_row.HasValue() && target_row->File.Change == change && (target_row->File.Action == EFileAction::MoveAdd || target_row->File.Action == EFileAction::Add))
		{
			const bool has_source = target_row->File.Action == EFileAction::MoveAdd && !IsCaseOnlyMove(*target_row);
			const String original_folded = has_source ? FoldPathCase(target_row->File.MoveSource.View()) : String();
			answer(target_folded, original_folded.View());

			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotExistingFile> found, opener.FindExisting(source, source_folded, move.HaveChange));

		if (!found.HasValue())
		{
			continue;
		}

		if (target_row.HasValue())
		{
			refusals.Add(EErrorCode::AlreadyExists, target, Format("{}, so nothing can move there", DescribeOpened(target_row->File)));

			continue;
		}

		Optional<ChangeId> target_base;

		if (!case_only)
		{
			CR_TRY_ASSIGN(target_base, opener.CheckAddTarget(target, target_folded));

			if (!target_base.HasValue())
			{
				continue;
			}
		}

		const ChangeId base = found->Revision.Change;
		const FileType source_type = found->File.IsLive() ? found->File.HeadType : found->Revision.Type;
		DepotOpenedRow added;
		added.Folded = case_only ? String(source_folded) : String(target_folded);
		added.LockFile = found->File.Id;
		added.File.Path = move.Target;
		added.File.Change = change;
		added.File.Action = EFileAction::MoveAdd;
		added.File.BaseChange = case_only ? base : *target_base;
		added.File.Type = move.bTypeFromUser ? move.Type : source_type;
		added.File.MoveSource = found->File.Path;
		CR_TRY_ASSIGN(const bool may_open, opener.LockForOpen(found->File, base, added.File.Type, added.File));

		if (!may_open)
		{
			DepotMovedFile& refused = moved.EmplaceBack();
			refused.Target = std::move(added.File);
			target_folded_paths.EmplaceBack();
			source_folded_paths.EmplaceBack();

			continue;
		}

		if (case_only)
		{
			CR_TRY(statements.InsertOpened(workspace, added));
			answer(target_folded, StringView());

			continue;
		}

		DepotOpenedRow removed;
		removed.Folded = source_folded;
		removed.LockFile = found->File.Id;
		removed.File.Path = found->File.Path;
		removed.File.Change = change;
		removed.File.Action = EFileAction::MoveDelete;
		removed.File.BaseChange = base;
		removed.File.Type = source_type;
		removed.File.MoveTarget = move.Target;
		CR_TRY(statements.InsertOpened(workspace, removed));
		CR_TRY(statements.InsertOpened(workspace, added));
		answer(target_folded, source_folded);
	}

	if (!refusals.IsEmpty())
	{
		return refusals.MakeError("moved");
	}

	for (size_t index = 0; index < moved.Size(); ++index)
	{
		DepotMovedFile& result = moved[index];

		if (result.Target.IsRefused())
		{
			continue;
		}

		CR_TRY(ReadBack(statements, workspace, target_folded_paths[index].View(), result.Target));

		if (result.bSourceOpened)
		{
			CR_TRY(ReadBack(statements, workspace, source_folded_paths[index].View(), result.Source));
		}
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return moved;
}

} // namespace CR

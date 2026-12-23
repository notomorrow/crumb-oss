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
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Server/Depot/DepotContentRows.hpp>
#include <Crumb/Server/Depot/DepotOpenedRows.hpp>
#include <Crumb/Server/Depot/DepotOpener.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

#include <algorithm>
#include <utility>

namespace CR {

using namespace DepotDetail;

namespace {

constexpr size_t kMaxShelfDescriptionSize = 64 * 1024;

constexpr StringView kShelfSelect =
	"SELECT sh.PendingChange, pc.Workspace, w.Name, w.Stream, '//' || d.Name || '/' || s.Name, "
	"sh.Owner, u.Name, sh.Time, pc.Description, "
	"(SELECT COUNT(*) FROM ShelvedFiles sf WHERE sf.PendingChange = sh.PendingChange), "
	"(SELECT COALESCE(SUM(sf.Size), 0) FROM ShelvedFiles sf WHERE sf.PendingChange = sh.PendingChange) "
	"FROM Shelves sh "
	"JOIN PendingChanges pc ON pc.Id = sh.PendingChange "
	"JOIN Workspaces w ON w.Id = pc.Workspace "
	"JOIN Streams s ON s.Id = w.Stream "
	"JOIN Depots d ON d.Id = s.Depot "
	"JOIN Users u ON u.Id = sh.Owner ";

bool HasContent(EFileAction action)
{
	return !IsRemovingAction(action);
}

DepotShelf ReadShelfRow(const Statement& statement)
{
	DepotShelf shelf;
	shelf.Change = statement.GetId<PendingChangeId>(0);
	shelf.Workspace = statement.GetId<WorkspaceId>(1);
	shelf.WorkspaceName = statement.GetText(2);
	shelf.Stream = statement.GetId<StreamId>(3);
	shelf.StreamRoot = statement.GetText(4);
	shelf.Owner = statement.GetId<UserId>(5);
	shelf.OwnerName = statement.GetText(6);
	shelf.Time = statement.GetUInt64(7);
	shelf.Description = statement.GetText(8);
	shelf.FileCount = static_cast<uint32>(statement.GetUInt64(9));
	shelf.TotalBytes = statement.GetUInt64(10);

	return shelf;
}

DepotResult<Optional<DepotShelf>> FindShelf(Database& database, PendingChangeId change)
{
	CR_TRY_ASSIGN(Statement select, database.Prepare(Format("{}WHERE sh.PendingChange = ?1", kShelfSelect).View()));
	CR_TRY(select.BindId(1, change));
	CR_TRY_ASSIGN(const bool found, select.Step());

	if (!found)
	{
		return Optional<DepotShelf>();
	}

	return Optional<DepotShelf>(ReadShelfRow(select));
}

DepotResult<DepotShelf> ReadShelf(Database& database, PendingChangeId change)
{
	CR_TRY_ASSIGN(Optional<DepotShelf> shelf, FindShelf(database, change));

	if (!shelf.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no shelf for pending change {}", change);
	}

	return std::move(*shelf);
}

DepotResult<Array<DepotShelvedFile>> ReadShelvedFiles(Database& database, PendingChangeId change)
{
	CR_TRY_ASSIGN(
		Statement select,
		database.Prepare("SELECT Path, Action, BaseChange, TypeBase, TypeFlags, KeepHead, Content, Size, MoveSource, FoldedPath "
		                 "FROM ShelvedFiles WHERE PendingChange = ?1 ORDER BY FoldedPath"));
	CR_TRY(select.BindId(1, change));

	Array<DepotShelvedFile> files;
	HashMap<String, size_t> index_by_folded;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			break;
		}

		DepotShelvedFile& file = files.EmplaceBack();
		file.Path = select.GetText(0);
		file.Action = static_cast<EFileAction>(select.GetInt64(1));
		file.BaseChange = select.GetId<ChangeId>(2);
		file.Type = ReadFileType(select, 3);
		file.Content = ReadHashBlob(select, 6);
		file.Size = select.GetUInt64(7);
		file.MoveSource = select.IsColumnNull(8) ? String() : String(select.GetText(8));
		index_by_folded.Insert(String(select.GetText(9)), files.Size() - 1);
	}

	for (const DepotShelvedFile& file : files)
	{
		if (file.Action != EFileAction::MoveAdd || file.MoveSource.IsEmpty())
		{
			continue;
		}

		const String source_folded = FoldPathCase(file.MoveSource.View());

		if (source_folded == FoldPathCase(file.Path.View()))
		{
			continue;
		}

		if (auto found = index_by_folded.Find(source_folded); found != index_by_folded.end())
		{
			if (files[found->Value].Action == EFileAction::MoveDelete)
			{
				files[found->Value].MoveTarget = file.Path;
			}
		}
	}

	return files;
}

DepotResult<Array<String>> CheckShelveFiles(PendingChangeId change, Span<const DepotSubmitFile> files, bool with_chunks)
{
	if (change == Depot::kDefaultPendingChange)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A shelf needs a numbered pending change, not the default one");
	}

	if (files.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Shelving needs at least one file");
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
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The shelf request names {} twice", file.Path);
		}

		if (file.Action == EFileAction::Branch || file.Action == EFileAction::Integrate)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Shelving {} with action {} is not supported", file.Path, file.Action);
		}

		if ((file.Action == EFileAction::MoveAdd) == file.MoveSource.IsEmpty())
		{
			return CR_MAKE_DEPOT_ERROR(
				InvalidArgument,
				"{} has action {}, and only a MoveAdd has a move source, which it must",
				file.Path,
				file.Action);
		}

		if (file.Action == EFileAction::MoveAdd)
		{
			CR_TRY(ValidateAndFoldPath(file.MoveSource.View()));
		}

		const bool removes = !HasContent(file.Action);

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
			ChunkedContent content;
			content.Id = file.Content;
			content.Size = file.Size;
			content.Chunks = file.Chunks;
			CR_TRY(ValidateChunkedContent(content));
		}

		folded_paths.PushBack(std::move(folded));
	}

	return folded_paths;
}

DepotResult<StreamId> CheckOpenedForShelve(
	Database& database,
	WorkspaceId workspace_id,
	UserId user,
	PendingChangeId change,
	Span<const DepotSubmitFile> files,
	Span<const String> folded_paths,
	Array<FileType>* out_opened_types = nullptr)
{
	CR_TRY_ASSIGN(const DepotWorkspace workspace, ReadOwnedWorkspace(database, workspace_id, user));
	CR_TRY(CheckStreamOpen(database, workspace.Settings.Stream));
	CR_TRY(CheckPendingChange(database, workspace_id, change));

	CR_TRY_ASSIGN(
		Statement find_opened,
		database.Prepare("SELECT PendingChange, Action, BaseChange, TypeBase, TypeFlags, KeepHead, MoveSource, MoveTarget "
		                 "FROM Opened WHERE Workspace = ?1 AND FoldedPath = ?2"));

	Array<String> not_opened;
	Array<String> wrong_action;
	Array<String> half_move;
	HashMap<String, size_t> plan_index;
	Array<String> move_partners(files.Size());

	if (out_opened_types != nullptr)
	{
		out_opened_types->Clear();
		out_opened_types->Resize(files.Size());
	}

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotSubmitFile& file = files[index];
		const String& folded = folded_paths[index];

		find_opened.Reset();
		CR_TRY(find_opened.BindAll(workspace_id, folded.View()));
		CR_TRY_ASSIGN(const bool is_opened, find_opened.Step());

		if (!is_opened || find_opened.GetId<PendingChangeId>(0) != change)
		{
			not_opened.PushBack(file.Path);
			find_opened.Reset();
			continue;
		}

		const EFileAction opened_action = static_cast<EFileAction>(find_opened.GetInt64(1));
		const ChangeId opened_base = find_opened.GetId<ChangeId>(2);
		const FileType opened_type = ReadFileType(find_opened, 3);
		const String opened_source(find_opened.IsColumnNull(6) ? StringView() : find_opened.GetText(6));
		const String opened_target(find_opened.IsColumnNull(7) ? StringView() : find_opened.GetText(7));
		find_opened.Reset();

		if (opened_action != file.Action ||
		    opened_base != file.BaseChange ||
		    opened_type != file.Type ||
		    FoldPathCase(opened_source.View()) != FoldPathCase(file.MoveSource.View()))
		{
			wrong_action.PushBack(file.Path);
			continue;
		}

		if (out_opened_types != nullptr)
		{
			(*out_opened_types)[index] = opened_type;
		}

		if (file.Action == EFileAction::MoveAdd)
		{
			const String source_folded = FoldPathCase(opened_source.View());

			if (source_folded != folded)
			{
				move_partners[index] = source_folded;
			}
		}
		else if (file.Action == EFileAction::MoveDelete)
		{
			move_partners[index] = FoldPathCase(opened_target.View());
		}

		plan_index.Insert(folded, index);
	}

	for (size_t index = 0; index < files.Size(); ++index)
	{
		if (move_partners[index].IsEmpty())
		{
			continue;
		}

		const EFileAction partner_action =
			files[index].Action == EFileAction::MoveAdd ? EFileAction::MoveDelete : EFileAction::MoveAdd;
		auto found = plan_index.Find(move_partners[index]);

		if (found == plan_index.end() || files[found->Value].Action != partner_action)
		{
			half_move.PushBack(files[index].Path);
		}
	}

	if (!not_opened.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   NotOpened,
				   "{} of the files are not opened in pending change {}, {} first",
				   not_opened.Size(),
				   change,
				   not_opened[0])
		    .WithPaths(std::move(not_opened));
	}

	if (!wrong_action.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   InvalidArgument,
				   "{} of the files are opened with another action, base, type or move source, {} first",
				   wrong_action.Size(),
				   wrong_action[0])
		    .WithPaths(std::move(wrong_action));
	}

	if (!half_move.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   InvalidArgument,
				   "{} of the files are one half of a move shelved without the other, {} first",
				   half_move.Size(),
				   half_move[0])
		    .WithPaths(std::move(half_move));
	}

	return workspace.Settings.Stream;
}

DepotResult<Array<ChangeId>> ReadChangesBetween(Database& database, FileId file, ChangeId after_change, ChangeId up_to_change)
{
	Array<ChangeId> changes;

	if (up_to_change <= after_change)
	{
		return changes;
	}

	CR_TRY_ASSIGN(
		Statement select,
		database.Prepare("SELECT Change FROM Revisions WHERE File = ?1 AND Change > ?2 AND Change <= ?3 "
		                 "ORDER BY Change ASC LIMIT ?4"));
	CR_TRY(select.BindAll(file, after_change, up_to_change, static_cast<int64>(kMaxUnshelveChangesBetween)));

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			break;
		}

		changes.PushBack(select.GetId<ChangeId>(0));
	}

	return changes;
}

DepotResult<bool> CheckUnshelveAddTargetFree(
	DepotOpenedStatements& statements,
	StreamId stream,
	WorkspaceId workspace,
	StringView path,
	StringView folded,
	ChangeId& out_base,
	String& out_reason)
{
	out_base = ChangeId{};
	CR_TRY_ASSIGN(const Optional<DepotFileRow> file, statements.FindFile(stream, folded));

	if (file.HasValue())
	{
		if (file->IsLive())
		{
			out_reason = Format("{} already exists at head (change {})", path, file->HeadChange);

			return false;
		}

		out_base = file->HeadChange;
	}

	for (size_t slash = folded.Find('/'); slash != kInvalidIndex; slash = folded.Find('/', slash + 1))
	{
		const String folder(folded.Substring(0, slash));
		CR_TRY_ASSIGN(const bool taken, statements.IsFileOrOpened(stream, workspace, folder.View()));

		if (taken)
		{
			out_reason = Format("{} would be below the file {}", path, path.Substring(0, slash));

			return false;
		}
	}

	CR_TRY_ASSIGN(const bool has_below, statements.HasFileBelow(stream, workspace, folded));

	if (has_below)
	{
		out_reason = Format("{} is a folder of other files", path);

		return false;
	}

	return true;
}

DepotUnshelveFile MakeRefusedUnshelve(
	const DepotShelvedFile& sf,
	PendingChangeId target_change,
	EErrorCode code,
	String detail)
{
	DepotUnshelveFile result;
	result.Outcome = EUnshelveOutcome::Refused;
	result.Opened.Path = sf.Path;
	result.Opened.Change = target_change;
	result.Opened.Action = sf.Action;
	result.Opened.BaseChange = sf.BaseChange;
	result.Opened.Type = sf.Type;
	result.Opened.MoveSource = sf.MoveSource;
	result.Opened.MoveTarget = sf.MoveTarget;
	result.Opened.Refusal = code;
	result.Content = sf.Content;
	result.Size = sf.Size;
	result.RefusalDetail = std::move(detail);

	return result;
}

bool IsShelvedCaseOnlyMove(const DepotShelvedFile& sf)
{
	return sf.Action == EFileAction::MoveAdd &&
	       !sf.MoveSource.IsEmpty() &&
	       FoldPathCase(sf.MoveSource.View()) == FoldPathCase(sf.Path.View());
}

struct ShelfSubmitTarget
{
	String Folded;
	bool bHasFile = false;
	FileId File = {};
	ChangeId Head = {};
	uint32 HeadNumber = 0;
	bool bLive = false;
	bool bCaseOnlyMove = false;
	size_t SourceIndex = kInvalidIndex;
};

} // namespace

DepotResult<DepotShelvePrepareResult> Depot::PrepareShelveContents(const DepotShelvePlan& plan)
{
	CR_TRY_ASSIGN(const Array<String> folded_paths, CheckShelveFiles(plan.Change, plan.Files, true));
	DepotShelvePrepareResult result;

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY_ASSIGN(
			result.Stream,
			CheckOpenedForShelve(reader.Get(), plan.Workspace, plan.User, plan.Change, plan.Files, folded_paths));
	}

	Array<ChunkedContentView> contents;
	HashSet<ContentHash> named;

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

	if (!contents.IsEmpty())
	{
		const uint64 now = NowSeconds();
		DatabasePool::WriterAccess writer = mPool.AcquireWriter();
		CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
		CR_TRY(ReadOwnedWorkspace(writer.Get(), plan.Workspace, plan.User));
		CR_TRY(InsertContents(writer.Get(), contents));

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
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
	CR_TRY_ASSIGN(Statement has_chunk, reader->Prepare("SELECT 1 FROM Chunks WHERE Hash = ?1"));
	HashSet<ContentHash> missing;

	for (const ChunkedContentView& content : contents)
	{
		for (const ContentChunk& chunk : content.Chunks)
		{
			has_chunk.Reset();
			CR_TRY(has_chunk.BindBlob(1, HashBlob(chunk.Hash)));
			CR_TRY_ASSIGN(const bool found, has_chunk.Step());

			if (!found && missing.Insert(chunk.Hash))
			{
				result.MissingChunks.PushBack(chunk.Hash);
			}
		}
	}

	if (result.MissingChunks.IsEmpty() && !contents.IsEmpty())
	{
		CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(reader.Get()));

		for (const ChunkedContentView& content : contents)
		{
			CR_TRY_ASSIGN(const Optional<ContentRow> row, statements.Find(content.Id));

			if (row.HasValue() && !row->bVerified && row->NumChunks > 1)
			{
				CR_TRY(statements.ReadChunkList(content.Id, result.UnverifiedContents.EmplaceBack()));
			}
		}
	}

	return result;
}

DepotResult<DepotShelveResult> Depot::CommitShelve(const DepotShelvePlan& plan)
{
	CR_TRY_ASSIGN(const Array<String> folded_paths, CheckShelveFiles(plan.Change, plan.Files, false));

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	Database& database = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));
	Array<FileType> opened_types;
	CR_TRY(CheckOpenedForShelve(database, plan.Workspace, plan.User, plan.Change, plan.Files, folded_paths, &opened_types));

	{
		CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(database));
		CR_TRY_ASSIGN(Statement verify_single, database.Prepare("UPDATE Contents SET Verified = 1 WHERE Id = ?1 AND NumChunks = 1"));
		CR_TRY_ASSIGN(Statement has_chunk, database.Prepare("SELECT 1 FROM Chunks WHERE Hash = ?1"));
		Array<ContentHash> missing_chunks;
		HashSet<ContentHash> missing_seen;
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
				ChunkedContent chunk_list;
				CR_TRY(statements.ReadChunkList(file.Content, chunk_list));

				for (const ContentChunk& chunk : chunk_list.Chunks)
				{
					has_chunk.Reset();
					CR_TRY(has_chunk.BindBlob(1, HashBlob(chunk.Hash)));
					CR_TRY_ASSIGN(const bool found, has_chunk.Step());

					if (!found && missing_seen.Insert(chunk.Hash))
					{
						missing_chunks.PushBack(chunk.Hash);
					}
				}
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

		if (!missing_chunks.IsEmpty())
		{
			DepotShelveResult incomplete;
			incomplete.bStored = false;
			incomplete.Change = plan.Change;
			incomplete.MissingChunks = std::move(missing_chunks);

			return incomplete;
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

	const uint64 now = NowSeconds();

	{
		CR_TRY_ASSIGN(
			Statement upsert_shelf,
			database.Prepare("INSERT INTO Shelves (PendingChange, Owner, Time) VALUES (?1, ?2, ?3) "
			                 "ON CONFLICT (PendingChange) DO UPDATE SET Time = excluded.Time"));
		CR_TRY(upsert_shelf.BindAll(plan.Change, plan.User, now));
		CR_TRY(upsert_shelf.Run());
	}

	HashSet<String> incoming_folded;

	for (const String& folded : folded_paths)
	{
		incoming_folded.Insert(folded);
	}

	HashMap<String, String> existing_move_target_by_source;

	{
		CR_TRY_ASSIGN(
			Statement find_moves,
			database.Prepare("SELECT FoldedPath, MoveSource FROM ShelvedFiles "
			                 "WHERE PendingChange = ?1 AND Action = ?2 AND MoveSource IS NOT NULL"));
		CR_TRY(find_moves.BindAll(plan.Change, static_cast<int64>(EFileAction::MoveAdd)));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_move, find_moves.Step());

			if (!has_move)
			{
				break;
			}

			const String target_folded(find_moves.GetText(0));
			const String source_folded = FoldPathCase(find_moves.GetText(1));

			if (source_folded != target_folded)
			{
				existing_move_target_by_source.Insert(source_folded, target_folded);
			}
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement find_existing,
			database.Prepare("SELECT Action, MoveSource FROM ShelvedFiles WHERE PendingChange = ?1 AND FoldedPath = ?2"));
		CR_TRY_ASSIGN(
			Statement delete_shelved,
			database.Prepare("DELETE FROM ShelvedFiles WHERE PendingChange = ?1 AND FoldedPath = ?2"));
		CR_TRY_ASSIGN(
			Statement upsert_file,
			database.Prepare("INSERT OR REPLACE INTO ShelvedFiles "
			                 "(PendingChange, FoldedPath, Path, Action, BaseChange, TypeBase, TypeFlags, KeepHead, "
			                 "Content, Size, MoveSource) "
			                 "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)"));
		CR_TRY_ASSIGN(ChunkStagingStatements staging, ChunkStagingStatements::Prepare(database));
		HashSet<ContentHash> made_permanent;

		for (size_t index = 0; index < plan.Files.Size(); ++index)
		{
			const DepotSubmitFile& file = plan.Files[index];
			const String& folded = folded_paths[index];

			find_existing.Reset();
			CR_TRY(find_existing.BindAll(plan.Change, folded.View()));
			CR_TRY_ASSIGN(const bool had_row, find_existing.Step());

			if (had_row)
			{
				const EFileAction old_action = static_cast<EFileAction>(find_existing.GetInt64(0));
				const String old_source(find_existing.IsColumnNull(1) ? StringView() : find_existing.GetText(1));
				find_existing.Reset();

				if (old_action == EFileAction::MoveAdd && !old_source.IsEmpty())
				{
					const String old_source_folded = FoldPathCase(old_source.View());

					if (old_source_folded != folded && !incoming_folded.Contains(old_source_folded))
					{
						delete_shelved.Reset();
						CR_TRY(delete_shelved.BindAll(plan.Change, old_source_folded.View()));
						CR_TRY(delete_shelved.Run());
					}
				}
				else if (old_action == EFileAction::MoveDelete)
				{
					if (auto found = existing_move_target_by_source.Find(folded);
					    found != existing_move_target_by_source.end() && !incoming_folded.Contains(found->Value))
					{
						delete_shelved.Reset();
						CR_TRY(delete_shelved.BindAll(plan.Change, found->Value.View()));
						CR_TRY(delete_shelved.Run());
					}
				}
			}
			else
			{
				find_existing.Reset();
			}

			upsert_file.Reset();
			CR_TRY(upsert_file.BindAll(
				plan.Change,
				folded.View(),
				file.Path.View(),
				static_cast<int64>(file.Action),
				file.BaseChange));
			CR_TRY(BindFileType(upsert_file, 6, opened_types[index]));

			if (HasContent(file.Action))
			{
				CR_TRY(upsert_file.BindBlob(9, HashBlob(file.Content)));
			}
			else
			{
				CR_TRY(upsert_file.BindNull(9));
			}

			CR_TRY(upsert_file.BindUInt64(10, file.Size));

			if (file.MoveSource.IsEmpty())
			{
				CR_TRY(upsert_file.BindNull(11));
			}
			else
			{
				CR_TRY(upsert_file.BindText(11, file.MoveSource.View()));
			}

			CR_TRY(upsert_file.Run());

			if (HasContent(file.Action) && made_permanent.Insert(file.Content))
			{
				CR_TRY(staging.MakePermanent(file.Content));
			}
		}
	}

	DepotShelveResult result;
	result.bStored = true;
	result.Change = plan.Change;
	result.Time = now;

	{
		CR_TRY_ASSIGN(
			Statement totals,
			database.Prepare("SELECT COUNT(*), COALESCE(SUM(Size), 0) FROM ShelvedFiles WHERE PendingChange = ?1"));
		CR_TRY(totals.BindId(1, plan.Change));
		CR_TRY(totals.Step());
		result.FileCount = static_cast<uint32>(totals.GetUInt64(0));
		result.TotalBytes = totals.GetUInt64(1);
	}

	CR_TRY(transaction.Commit());

	return result;
}

DepotResult<Array<DepotShelf>> Depot::ListShelves(Optional<UserId> owner, Optional<StreamId> stream)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement select,
		reader->Prepare(Format("{}WHERE (?1 IS NULL OR sh.Owner = ?1) AND (?2 IS NULL OR w.Stream = ?2) "
		                       "ORDER BY sh.Time DESC, sh.PendingChange DESC",
		                       kShelfSelect)
		                    .View()));

	if (owner.HasValue())
	{
		CR_TRY(select.BindId(1, *owner));
	}

	if (stream.HasValue())
	{
		CR_TRY(select.BindId(2, *stream));
	}

	Array<DepotShelf> shelves;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			return shelves;
		}

		shelves.PushBack(ReadShelfRow(select));
	}
}

DepotResult<DepotShelf> Depot::DescribeShelf(PendingChangeId change, Array<DepotShelvedFile>& out_files)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
	CR_TRY_ASSIGN(DepotShelf shelf, ReadShelf(reader.Get(), change));
	CR_TRY_ASSIGN(out_files, ReadShelvedFiles(reader.Get(), change));

	return shelf;
}

DepotResult<DepotDeleteShelfResult> Depot::DeleteShelf(
	PendingChangeId change,
	UserId user,
	bool is_admin,
	Span<const PathPattern> patterns)
{
	if (change == kDefaultPendingChange)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The default pending change has no shelf");
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	Database& database = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));
	CR_TRY_ASSIGN(const Optional<DepotShelf> shelf, FindShelf(database, change));

	if (!shelf.HasValue())
	{
		return DepotDeleteShelfResult{};
	}

	if (shelf->Owner != user && !is_admin)
	{
		return CR_MAKE_DEPOT_ERROR(
			PermissionDenied,
			"Shelf {} belongs to {}, so only {} or an administrator may delete it",
			change,
			shelf->OwnerName,
			shelf->OwnerName);
	}

	DepotDeleteShelfResult result;

	if (patterns.IsEmpty())
	{
		CR_TRY_ASSIGN(Statement remove, database.Prepare("DELETE FROM Shelves WHERE PendingChange = ?1"));
		CR_TRY(remove.BindId(1, change));
		CR_TRY(remove.Run());
		result.bDeleted = true;
		result.FilesRemoved = shelf->FileCount;
		result.FilesRemaining = 0;
		CR_TRY(transaction.Commit());

		return result;
	}

	CR_TRY_ASSIGN(const Array<DepotShelvedFile> files, ReadShelvedFiles(database, change));
	HashSet<String> to_remove;

	for (const DepotShelvedFile& file : files)
	{
		const String folded = FoldPathCase(file.Path.View());
		bool matched = false;

		for (const PathPattern& pattern : patterns)
		{
			if (pattern.MatchesFolded(folded.View()))
			{
				matched = true;
				break;
			}
		}

		if (!matched)
		{
			continue;
		}

		to_remove.Insert(folded);

		if (file.Action == EFileAction::MoveAdd && !file.MoveSource.IsEmpty())
		{
			to_remove.Insert(FoldPathCase(file.MoveSource.View()));
		}
		else if (file.Action == EFileAction::MoveDelete && !file.MoveTarget.IsEmpty())
		{
			to_remove.Insert(FoldPathCase(file.MoveTarget.View()));
		}
	}

	if (!to_remove.IsEmpty())
	{
		CR_TRY_ASSIGN(
			Statement remove_file,
			database.Prepare("DELETE FROM ShelvedFiles WHERE PendingChange = ?1 AND FoldedPath = ?2"));

		for (const DepotShelvedFile& file : files)
		{
			const String folded = FoldPathCase(file.Path.View());

			if (!to_remove.Contains(folded))
			{
				continue;
			}

			remove_file.Reset();
			CR_TRY(remove_file.BindAll(change, folded.View()));
			CR_TRY(remove_file.Run());
			++result.FilesRemoved;
		}

		result.FilesRemaining = static_cast<uint32>(files.Size() - result.FilesRemoved);
		result.bDeleted = result.FilesRemoved > 0;

		if (result.FilesRemaining == 0)
		{
			CR_TRY_ASSIGN(Statement remove_shelf, database.Prepare("DELETE FROM Shelves WHERE PendingChange = ?1"));
			CR_TRY(remove_shelf.BindId(1, change));
			CR_TRY(remove_shelf.Run());
		}
	}
	else
	{
		result.FilesRemaining = static_cast<uint32>(files.Size());
	}

	CR_TRY(transaction.Commit());

	return result;
}

DepotResult<Array<DepotUnshelveFile>> Depot::UnshelveFiles(
	WorkspaceId workspace_id,
	UserId user,
	PendingChangeId shelf_change,
	PendingChangeId target_change,
	bool force,
	Span<const DepotUnshelveEntry> entries)
{
	if (shelf_change == kDefaultPendingChange)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Unshelve needs a numbered pending change for the shelf");
	}

	if (entries.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Unshelve needs at least one file");
	}

	Array<String> entry_folded;
	entry_folded.Reserve(entries.Size());
	HashMap<String, size_t> entry_index;

	for (size_t index = 0; index < entries.Size(); ++index)
	{
		CR_TRY_ASSIGN(String folded, ValidateAndFoldPath(entries[index].Path.View()));

		if (!entry_index.Insert(folded, index))
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Unshelve names {} twice", entries[index].Path);
		}

		entry_folded.PushBack(std::move(folded));
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	Database& database = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));
	CR_TRY_ASSIGN(const DepotWorkspace workspace, ReadOwnedWorkspace(database, workspace_id, user));
	CR_TRY(CheckStreamOpen(database, workspace.Settings.Stream));
	CR_TRY(CheckPendingChange(database, workspace_id, target_change));
	CR_TRY_ASSIGN(const DepotShelf shelf, ReadShelf(database, shelf_change));

	if (shelf.Stream != workspace.Settings.Stream)
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"Shelf {} belongs to stream {}, not this workspace's stream {}",
			shelf_change,
			shelf.StreamRoot,
			workspace.StreamRoot);
	}

	CR_TRY_ASSIGN(const Array<DepotShelvedFile> shelved_files, ReadShelvedFiles(database, shelf_change));
	HashMap<String, size_t> shelf_index;

	for (size_t index = 0; index < shelved_files.Size(); ++index)
	{
		shelf_index.Insert(FoldPathCase(shelved_files[index].Path.View()), index);
	}

	Array<const DepotShelvedFile*> matched_shelved(entries.Size());

	for (size_t index = 0; index < entries.Size(); ++index)
	{
		auto found = shelf_index.Find(entry_folded[index]);

		if (found == shelf_index.end())
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "{} is not on shelf {}", entries[index].Path, shelf_change);
		}

		matched_shelved[index] = &shelved_files[found->Value];
	}

	for (size_t index = 0; index < entries.Size(); ++index)
	{
		const DepotShelvedFile& sf = *matched_shelved[index];

		if (sf.Action == EFileAction::MoveAdd && !IsShelvedCaseOnlyMove(sf))
		{
			const String source_folded = FoldPathCase(sf.MoveSource.View());

			if (!entry_index.Contains(source_folded))
			{
				return CR_MAKE_DEPOT_ERROR(
					InvalidArgument,
					"{} is a move target on shelf {} whose source {} must be unshelved with it",
					sf.Path,
					shelf_change,
					sf.MoveSource);
			}
		}
		else if (sf.Action == EFileAction::MoveDelete && !sf.MoveTarget.IsEmpty())
		{
			const String target_folded = FoldPathCase(sf.MoveTarget.View());

			if (!entry_index.Contains(target_folded))
			{
				return CR_MAKE_DEPOT_ERROR(
					InvalidArgument,
					"{} is a move source on shelf {} whose target {} must be unshelved with it",
					sf.Path,
					shelf_change,
					sf.MoveTarget);
			}
		}
	}

	CR_TRY_ASSIGN(const ChangeId newest, ReadNewestChange(database));
	CR_TRY_ASSIGN(DepotOpenedStatements statements, DepotOpenedStatements::Prepare(database));
	DepotRefusals unused_refusals;
	DepotOpener opener(statements, workspace, newest, unused_refusals);

	Array<DepotUnshelveFile> results(entries.Size());
	Array<bool> handled(entries.Size());

	for (size_t index = 0; index < handled.Size(); ++index)
	{
		handled[index] = false;
	}

	for (size_t index = 0; index < entries.Size(); ++index)
	{
		if (handled[index])
		{
			continue;
		}

		const DepotShelvedFile& sf = *matched_shelved[index];
		const String& folded = entry_folded[index];
		const ChangeId have_change = entries[index].HaveChange;

		const bool is_move_pair =
			(sf.Action == EFileAction::MoveDelete && !sf.MoveTarget.IsEmpty()) ||
			(sf.Action == EFileAction::MoveAdd && !IsShelvedCaseOnlyMove(sf));

		if (is_move_pair)
		{
			const size_t source_idx =
				sf.Action == EFileAction::MoveDelete ? index : entry_index.Find(FoldPathCase(sf.MoveSource.View()))->Value;
			const size_t target_idx =
				sf.Action == EFileAction::MoveAdd ? index : entry_index.Find(FoldPathCase(sf.MoveTarget.View()))->Value;
			handled[source_idx] = true;
			handled[target_idx] = true;

			const DepotShelvedFile& src_sf = *matched_shelved[source_idx];
			const DepotShelvedFile& dst_sf = *matched_shelved[target_idx];
			const String& src_folded = entry_folded[source_idx];
			const String& dst_folded = entry_folded[target_idx];
			const ChangeId src_have_change = entries[source_idx].HaveChange;

			CR_TRY_ASSIGN(Optional<DepotOpenedRow> existing_src, statements.FindOpened(workspace_id, src_folded.View()));
			CR_TRY_ASSIGN(Optional<DepotOpenedRow> existing_dst, statements.FindOpened(workspace_id, dst_folded.View()));

			if (existing_src.HasValue() || existing_dst.HasValue())
			{
				const bool same_move =
					existing_src.HasValue() && existing_dst.HasValue() && existing_src->File.Action == EFileAction::MoveDelete && existing_dst->File.Action == EFileAction::MoveAdd && FoldPathCase(existing_dst->File.MoveSource.View()) == src_folded;

				if (!force || !same_move)
				{
					const String detail = existing_src.HasValue() ? DescribeOpened(existing_src->File) : DescribeOpened(existing_dst->File);
					results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, EErrorCode::AlreadyExists, detail);
					results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, EErrorCode::AlreadyExists, detail);
					continue;
				}

				const bool both_text =
					existing_dst->File.Type.Base == EFileTypeBase::Text && dst_sf.Type.Base == EFileTypeBase::Text;

				if (both_text)
				{
					const ChangeId merge_base = std::min(existing_src->File.BaseChange, src_sf.BaseChange);
					const ChangeId target_base = std::max(existing_src->File.BaseChange, src_sf.BaseChange);

					existing_src->File.Change = target_change;
					existing_src->File.BaseChange = merge_base;
					existing_src->File.bNeedsResolve = true;
					existing_dst->File.Change = target_change;
					existing_dst->File.bNeedsResolve = true;
					CR_TRY(statements.UpdateOpened(workspace_id, *existing_src));
					CR_TRY(statements.UpdateOpened(workspace_id, *existing_dst));

					CR_TRY_ASSIGN(const Optional<DepotOpenedRow> updated_src, statements.FindOpened(workspace_id, src_folded.View()));
					CR_TRY_ASSIGN(const Optional<DepotOpenedRow> updated_dst, statements.FindOpened(workspace_id, dst_folded.View()));

					results[source_idx].Opened = updated_src->File;
					results[source_idx].Outcome = EUnshelveOutcome::ScheduleShelfResolve;
					results[source_idx].TargetBase = target_base;
					results[source_idx].Content = src_sf.Content;
					results[source_idx].Size = src_sf.Size;

					results[target_idx].Opened = updated_dst->File;
					results[target_idx].Outcome = EUnshelveOutcome::ScheduleShelfResolve;
					results[target_idx].TargetBase = target_base;
					results[target_idx].Content = dst_sf.Content;
					results[target_idx].Size = dst_sf.Size;
					continue;
				}

				CR_TRY_ASSIGN(const Optional<DepotFileRow> src_file, statements.FindFile(workspace.Settings.Stream, src_folded.View()));
				const bool is_exclusive =
					src_sf.Type.HasFlag(EFileTypeFlags::Exclusive) ||
					dst_sf.Type.HasFlag(EFileTypeFlags::Exclusive) ||
					(src_file.HasValue() && src_file->HeadType.HasFlag(EFileTypeFlags::Exclusive));

				if (is_exclusive && existing_src->LockFile != FileId{})
				{
					DepotOpenedFile lock_refused;
					CR_TRY_ASSIGN(const bool took, opener.TakeLock(existing_src->LockFile, lock_refused));

					if (!took)
					{
						results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, lock_refused.Refusal, String());
						results[source_idx].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
						results[source_idx].Opened.LockUserName = lock_refused.LockUserName;
						results[source_idx].Opened.LockTime = lock_refused.LockTime;
						results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, lock_refused.Refusal, String());
						results[target_idx].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
						results[target_idx].Opened.LockUserName = lock_refused.LockUserName;
						results[target_idx].Opened.LockTime = lock_refused.LockTime;
						continue;
					}
				}

				ChangeId have_rev_change = {};

				if (src_file.HasValue() && src_have_change > ChangeId{} && src_have_change <= newest)
				{
					CR_TRY_ASSIGN(const Optional<DepotRevisionRow> have_rev, statements.FindRevisionAt(src_file->Id, src_have_change));

					if (have_rev.HasValue() && !IsRemovingAction(have_rev->Action))
					{
						have_rev_change = have_rev->Change;
					}
				}

				const ChangeId new_base = std::max(existing_src->File.BaseChange, src_sf.BaseChange);
				const bool still_needs_resolve = !is_exclusive && have_rev_change > new_base;

				existing_src->File.Change = target_change;
				existing_src->File.BaseChange = new_base;
				existing_src->File.Type = src_sf.Type;
				existing_src->File.MoveTarget = dst_sf.Path;
				existing_src->File.bNeedsResolve = still_needs_resolve;
				existing_dst->File.Change = target_change;
				existing_dst->File.Path = dst_sf.Path;
				existing_dst->File.Type = dst_sf.Type;
				existing_dst->File.bNeedsResolve = still_needs_resolve;
				CR_TRY(statements.UpdateOpened(workspace_id, *existing_src));
				CR_TRY(statements.UpdateOpened(workspace_id, *existing_dst));

				CR_TRY_ASSIGN(const Optional<DepotOpenedRow> updated_src, statements.FindOpened(workspace_id, src_folded.View()));
				CR_TRY_ASSIGN(const Optional<DepotOpenedRow> updated_dst, statements.FindOpened(workspace_id, dst_folded.View()));

				results[source_idx].Opened = updated_src->File;
				results[source_idx].Outcome = EUnshelveOutcome::ReplaceLocal;
				results[source_idx].Content = src_sf.Content;
				results[source_idx].Size = src_sf.Size;

				results[target_idx].Opened = updated_dst->File;
				results[target_idx].Outcome = EUnshelveOutcome::ReplaceLocal;
				results[target_idx].Content = dst_sf.Content;
				results[target_idx].Size = dst_sf.Size;
				continue;
			}

			CR_TRY_ASSIGN(const Optional<DepotFileRow> src_file, statements.FindFile(workspace.Settings.Stream, src_folded.View()));

			if (!src_file.HasValue())
			{
				const String detail = Format("{} is not in the stream", src_sf.Path);
				results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, EErrorCode::NotFound, detail);
				results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, EErrorCode::NotFound, detail);
				continue;
			}

			ChangeId target_add_base = {};
			String target_reason;
			CR_TRY_ASSIGN(
				const bool target_free,
				CheckUnshelveAddTargetFree(
					statements,
					workspace.Settings.Stream,
					workspace_id,
					dst_sf.Path.View(),
					dst_folded.View(),
					target_add_base,
					target_reason));

			if (!target_free)
			{
				results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, EErrorCode::AlreadyExists, target_reason);
				results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, EErrorCode::AlreadyExists, target_reason);
				continue;
			}

			DepotOpenedFile lock_refused;
			CR_TRY_ASSIGN(const bool lock_free, opener.CheckLockFree(src_file->Id, lock_refused));

			if (!lock_free)
			{
				results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, lock_refused.Refusal, String());
				results[source_idx].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
				results[source_idx].Opened.LockUserName = lock_refused.LockUserName;
				results[source_idx].Opened.LockTime = lock_refused.LockTime;
				results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, lock_refused.Refusal, String());
				results[target_idx].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
				results[target_idx].Opened.LockUserName = lock_refused.LockUserName;
				results[target_idx].Opened.LockTime = lock_refused.LockTime;
				continue;
			}

			ChangeId have_rev_change = {};

			if (src_have_change > ChangeId{} && src_have_change <= newest)
			{
				CR_TRY_ASSIGN(const Optional<DepotRevisionRow> have_rev, statements.FindRevisionAt(src_file->Id, src_have_change));

				if (have_rev.HasValue() && !IsRemovingAction(have_rev->Action))
				{
					have_rev_change = have_rev->Change;
				}
			}

			const bool is_exclusive =
				src_sf.Type.HasFlag(EFileTypeFlags::Exclusive) ||
				dst_sf.Type.HasFlag(EFileTypeFlags::Exclusive) ||
				src_file->HeadType.HasFlag(EFileTypeFlags::Exclusive);
			const bool workspace_newer = have_rev_change > src_sf.BaseChange;
			const bool head_newer = src_file->HeadChange > src_sf.BaseChange;
			ChangeId open_src_base = src_sf.BaseChange;
			bool needs_resolve = false;
			EUnshelveOutcome outcome = EUnshelveOutcome::Opened;

			if (is_exclusive)
			{
				if (!src_file->IsLive())
				{
					CR_TRY_ASSIGN(Array<ChangeId> between, ReadChangesBetween(database, src_file->Id, src_sf.BaseChange, src_file->HeadChange));
					const String detail = Format("{} was deleted at change {}", src_sf.Path, src_file->HeadChange);
					results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, EErrorCode::OutOfDate, detail);
					results[source_idx].ChangesBetween = between;
					results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, EErrorCode::OutOfDate, detail);
					results[target_idx].ChangesBetween = std::move(between);
					continue;
				}

				if (workspace_newer || head_newer)
				{
					const ChangeId upper = std::max(have_rev_change, src_file->HeadChange);
					CR_TRY_ASSIGN(Array<ChangeId> between, ReadChangesBetween(database, src_file->Id, src_sf.BaseChange, upper));

					if (!force)
					{
						const String detail = Format("exclusive file has newer revisions since base {}", src_sf.BaseChange);
						results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, EErrorCode::OutOfDate, detail);
						results[source_idx].Opened.HeadChange = src_file->HeadChange;
						results[source_idx].ChangesBetween = between;
						results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, EErrorCode::OutOfDate, detail);
						results[target_idx].Opened.HeadChange = src_file->HeadChange;
						results[target_idx].ChangesBetween = std::move(between);
						continue;
					}

					open_src_base = src_file->HeadChange;
				}

				CR_TRY_ASSIGN(const bool took, opener.TakeLock(src_file->Id, lock_refused));

				if (!took)
				{
					results[source_idx] = MakeRefusedUnshelve(src_sf, target_change, lock_refused.Refusal, String());
					results[source_idx].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
					results[source_idx].Opened.LockUserName = lock_refused.LockUserName;
					results[source_idx].Opened.LockTime = lock_refused.LockTime;
					results[target_idx] = MakeRefusedUnshelve(dst_sf, target_change, lock_refused.Refusal, String());
					results[target_idx].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
					results[target_idx].Opened.LockUserName = lock_refused.LockUserName;
					results[target_idx].Opened.LockTime = lock_refused.LockTime;
					continue;
				}
			}
			else if (workspace_newer)
			{
				needs_resolve = true;
				outcome = EUnshelveOutcome::OpenedNeedsResolve;
			}

			DepotOpenedRow src_row;
			src_row.Folded = src_folded;
			src_row.LockFile = src_file->Id;
			src_row.File.Path = src_sf.Path;
			src_row.File.Change = target_change;
			src_row.File.Action = EFileAction::MoveDelete;
			src_row.File.BaseChange = open_src_base;
			src_row.File.Type = src_sf.Type;
			src_row.File.MoveTarget = dst_sf.Path;
			src_row.File.bNeedsResolve = needs_resolve;
			CR_TRY(statements.InsertOpened(workspace_id, src_row));

			DepotOpenedRow dst_row;
			dst_row.Folded = dst_folded;
			dst_row.LockFile = src_file->Id;
			dst_row.File.Path = dst_sf.Path;
			dst_row.File.Change = target_change;
			dst_row.File.Action = EFileAction::MoveAdd;
			dst_row.File.BaseChange = target_add_base;
			dst_row.File.Type = dst_sf.Type;
			dst_row.File.MoveSource = src_sf.Path;
			dst_row.File.bNeedsResolve = needs_resolve;
			CR_TRY(statements.InsertOpened(workspace_id, dst_row));

			CR_TRY_ASSIGN(const Optional<DepotOpenedRow> read_src, statements.FindOpened(workspace_id, src_folded.View()));
			CR_TRY_ASSIGN(const Optional<DepotOpenedRow> read_dst, statements.FindOpened(workspace_id, dst_folded.View()));

			results[source_idx].Opened = read_src->File;
			results[source_idx].Outcome = outcome;
			results[source_idx].Content = src_sf.Content;
			results[source_idx].Size = src_sf.Size;

			results[target_idx].Opened = read_dst->File;
			results[target_idx].Outcome = outcome;
			results[target_idx].Content = dst_sf.Content;
			results[target_idx].Size = dst_sf.Size;
			continue;
		}

		handled[index] = true;
		CR_TRY_ASSIGN(Optional<DepotOpenedRow> existing, statements.FindOpened(workspace_id, folded.View()));

		if (existing.HasValue())
		{
			if (!force)
			{
				results[index] = MakeRefusedUnshelve(sf, target_change, EErrorCode::AlreadyExists, DescribeOpened(existing->File));
				continue;
			}

			const bool both_text_content =
				existing->File.Action == sf.Action &&
				existing->File.Type.Base == EFileTypeBase::Text &&
				sf.Type.Base == EFileTypeBase::Text &&
				HasContent(existing->File.Action) &&
				HasContent(sf.Action) &&
				existing->File.Action != EFileAction::MoveAdd &&
				sf.Action != EFileAction::MoveAdd;

			if (both_text_content)
			{
				ChangeId target_base = existing->File.BaseChange;

				if (existing->File.Action != EFileAction::Add)
				{
					const ChangeId merge_base = std::min(existing->File.BaseChange, sf.BaseChange);
					target_base = std::max(existing->File.BaseChange, sf.BaseChange);
					existing->File.BaseChange = merge_base;
				}

				existing->File.Change = target_change;
				existing->File.bNeedsResolve = true;
				CR_TRY(statements.UpdateOpened(workspace_id, *existing));
				CR_TRY_ASSIGN(const Optional<DepotOpenedRow> updated, statements.FindOpened(workspace_id, folded.View()));

				results[index].Opened = updated->File;
				results[index].Outcome = EUnshelveOutcome::ScheduleShelfResolve;
				results[index].TargetBase = target_base;
				results[index].Content = sf.Content;
				results[index].Size = sf.Size;
				continue;
			}

			const bool existing_is_move =
				existing->File.Action == EFileAction::MoveAdd || existing->File.Action == EFileAction::MoveDelete;
			const bool add_mismatch = (existing->File.Action == EFileAction::Add) != (sf.Action == EFileAction::Add);

			if (existing_is_move || add_mismatch)
			{
				results[index] = MakeRefusedUnshelve(sf, target_change, EErrorCode::AlreadyExists, DescribeOpened(existing->File));
				continue;
			}

			Optional<DepotFileRow> file_row;

			if (sf.Action != EFileAction::Add)
			{
				CR_TRY_ASSIGN(file_row, statements.FindFile(workspace.Settings.Stream, folded.View()));
			}

			const bool is_exclusive =
				sf.Type.HasFlag(EFileTypeFlags::Exclusive) ||
				(file_row.HasValue() && file_row->HeadType.HasFlag(EFileTypeFlags::Exclusive));

			if (is_exclusive && existing->LockFile != FileId{})
			{
				DepotOpenedFile lock_refused;
				CR_TRY_ASSIGN(const bool took, opener.TakeLock(existing->LockFile, lock_refused));

				if (!took)
				{
					results[index] = MakeRefusedUnshelve(sf, target_change, lock_refused.Refusal, String());
					results[index].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
					results[index].Opened.LockUserName = lock_refused.LockUserName;
					results[index].Opened.LockTime = lock_refused.LockTime;
					continue;
				}
			}

			ChangeId have_rev_change = {};

			if (file_row.HasValue() && have_change > ChangeId{} && have_change <= newest)
			{
				CR_TRY_ASSIGN(const Optional<DepotRevisionRow> have_rev, statements.FindRevisionAt(file_row->Id, have_change));

				if (have_rev.HasValue() && !IsRemovingAction(have_rev->Action))
				{
					have_rev_change = have_rev->Change;
				}
			}

			const ChangeId new_base = std::max(existing->File.BaseChange, sf.BaseChange);
			const bool still_needs_resolve = !is_exclusive && sf.Action != EFileAction::Add && have_rev_change > new_base;

			existing->File.Change = target_change;
			existing->File.Action = sf.Action;
			existing->File.Type = sf.Type;
			existing->File.BaseChange = new_base;
			existing->File.bNeedsResolve = still_needs_resolve;

			if (sf.Action == EFileAction::MoveAdd)
			{
				existing->File.Path = sf.Path;
				existing->File.MoveSource = sf.MoveSource;
				existing->File.MoveTarget = String();
			}
			else
			{
				if (sf.Action == EFileAction::Add)
				{
					existing->File.Path = sf.Path;
				}

				existing->File.MoveSource = String();
				existing->File.MoveTarget = String();
			}

			CR_TRY(statements.UpdateOpened(workspace_id, *existing));
			CR_TRY_ASSIGN(const Optional<DepotOpenedRow> updated, statements.FindOpened(workspace_id, folded.View()));

			results[index].Opened = updated->File;
			results[index].Outcome = EUnshelveOutcome::ReplaceLocal;
			results[index].Content = sf.Content;
			results[index].Size = sf.Size;
			continue;
		}

		if (sf.Action == EFileAction::Add)
		{
			ChangeId add_base = {};
			String reason;
			CR_TRY_ASSIGN(
				const bool free,
				CheckUnshelveAddTargetFree(
					statements,
					workspace.Settings.Stream,
					workspace_id,
					sf.Path.View(),
					folded.View(),
					add_base,
					reason));

			if (!free)
			{
				results[index] = MakeRefusedUnshelve(sf, target_change, EErrorCode::AlreadyExists, std::move(reason));
				continue;
			}

			DepotOpenedRow row;
			row.Folded = folded;
			row.File.Path = sf.Path;
			row.File.Change = target_change;
			row.File.Action = EFileAction::Add;
			row.File.BaseChange = add_base;
			row.File.Type = sf.Type;
			CR_TRY(statements.InsertOpened(workspace_id, row));
			CR_TRY_ASSIGN(const Optional<DepotOpenedRow> read_row, statements.FindOpened(workspace_id, folded.View()));

			results[index].Opened = read_row->File;
			results[index].Outcome = EUnshelveOutcome::Opened;
			results[index].Content = sf.Content;
			results[index].Size = sf.Size;
			continue;
		}

		CR_TRY_ASSIGN(const Optional<DepotFileRow> file_row, statements.FindFile(workspace.Settings.Stream, folded.View()));

		if (!file_row.HasValue())
		{
			results[index] = MakeRefusedUnshelve(sf, target_change, EErrorCode::NotFound, Format("{} is not in the stream", sf.Path));
			continue;
		}

		DepotOpenedFile lock_refused;
		CR_TRY_ASSIGN(const bool lock_free, opener.CheckLockFree(file_row->Id, lock_refused));

		if (!lock_free)
		{
			results[index] = MakeRefusedUnshelve(sf, target_change, lock_refused.Refusal, String());
			results[index].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
			results[index].Opened.LockUserName = lock_refused.LockUserName;
			results[index].Opened.LockTime = lock_refused.LockTime;
			continue;
		}

		ChangeId have_rev_change = {};

		if (have_change > ChangeId{} && have_change <= newest)
		{
			CR_TRY_ASSIGN(const Optional<DepotRevisionRow> have_rev, statements.FindRevisionAt(file_row->Id, have_change));

			if (have_rev.HasValue() && !IsRemovingAction(have_rev->Action))
			{
				have_rev_change = have_rev->Change;
			}
		}

		const bool is_exclusive =
			sf.Type.HasFlag(EFileTypeFlags::Exclusive) || file_row->HeadType.HasFlag(EFileTypeFlags::Exclusive);
		const bool workspace_newer = have_rev_change > sf.BaseChange;
		const bool head_newer = file_row->HeadChange > sf.BaseChange;
		ChangeId open_base = sf.BaseChange;
		bool needs_resolve = false;
		EUnshelveOutcome outcome = EUnshelveOutcome::Opened;

		if (is_exclusive)
		{
			if (!file_row->IsLive())
			{
				CR_TRY_ASSIGN(Array<ChangeId> between, ReadChangesBetween(database, file_row->Id, sf.BaseChange, file_row->HeadChange));
				results[index] = MakeRefusedUnshelve(
					sf,
					target_change,
					EErrorCode::OutOfDate,
					Format("{} was deleted at change {}", sf.Path, file_row->HeadChange));
				results[index].ChangesBetween = std::move(between);
				continue;
			}

			if (workspace_newer || head_newer)
			{
				const ChangeId upper = std::max(have_rev_change, file_row->HeadChange);
				CR_TRY_ASSIGN(Array<ChangeId> between, ReadChangesBetween(database, file_row->Id, sf.BaseChange, upper));

				if (!force)
				{
					results[index] = MakeRefusedUnshelve(
						sf,
						target_change,
						EErrorCode::OutOfDate,
						Format("exclusive file has newer revisions since base {}", sf.BaseChange));
					results[index].Opened.HeadChange = file_row->HeadChange;
					results[index].ChangesBetween = std::move(between);
					continue;
				}

				open_base = file_row->HeadChange;
			}

			CR_TRY_ASSIGN(const bool took, opener.TakeLock(file_row->Id, lock_refused));

			if (!took)
			{
				results[index] = MakeRefusedUnshelve(sf, target_change, lock_refused.Refusal, String());
				results[index].Opened.LockWorkspaceName = lock_refused.LockWorkspaceName;
				results[index].Opened.LockUserName = lock_refused.LockUserName;
				results[index].Opened.LockTime = lock_refused.LockTime;
				continue;
			}
		}
		else if (workspace_newer)
		{
			needs_resolve = true;
			outcome = EUnshelveOutcome::OpenedNeedsResolve;
		}

		DepotOpenedRow row;
		row.Folded = folded;
		row.LockFile = file_row->Id;
		row.File.Path = sf.Path;
		row.File.Change = target_change;
		row.File.Action = sf.Action;
		row.File.BaseChange = open_base;
		row.File.Type = sf.Type;
		row.File.MoveSource = sf.MoveSource;
		row.File.bNeedsResolve = needs_resolve;
		CR_TRY(statements.InsertOpened(workspace_id, row));
		CR_TRY_ASSIGN(const Optional<DepotOpenedRow> read_row, statements.FindOpened(workspace_id, folded.View()));

		results[index].Opened = read_row->File;
		results[index].Outcome = outcome;
		results[index].Content = sf.Content;
		results[index].Size = sf.Size;
	}

	statements = DepotOpenedStatements();
	CR_TRY(transaction.Commit());

	return results;
}

DepotResult<DepotCommitResult> Depot::SubmitShelf(
	UserId user,
	const UUID& submit_key,
	PendingChangeId change,
	StringView description_override,
	DepotShelfPathCheck check_path)
{
	if (submit_key == UUID::Invalid())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Submitting a shelf needs a submit key");
	}

	if (change == kDefaultPendingChange)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Submitting a shelf needs a numbered pending change");
	}

	const String key_text = submit_key.ToString();
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	Database& database = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));

	{
		CR_TRY_ASSIGN(Statement find, database.Prepare("SELECT Id, User, Time FROM Changes WHERE SubmitKey = ?1"));
		CR_TRY(find.BindText(1, key_text.View()));
		CR_TRY_ASSIGN(const bool found, find.Step());

		if (found)
		{
			if (find.GetId<UserId>(1) != user)
			{
				return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The submit key {} was used by another user", key_text);
			}

			return DepotCommitResult{find.GetId<ChangeId>(0), find.GetUInt64(2), true};
		}
	}

	CR_TRY_ASSIGN(const DepotShelf shelf, ReadShelf(database, change));
	CR_TRY(CheckStreamOpen(database, shelf.Stream));

	const String description =
		description_override.Trimmed().IsEmpty() ? shelf.Description : String(description_override);

	if (description.View().Trimmed().IsEmpty() || description.Size() > kMaxShelfDescriptionSize)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A change needs a description of 1 to {} bytes", kMaxShelfDescriptionSize);
	}

	CR_TRY_ASSIGN(const Array<DepotShelvedFile> files, ReadShelvedFiles(database, change));

	if (files.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Shelf {} has no files to submit", change);
	}

	if (check_path)
	{
		for (const DepotShelvedFile& file : files)
		{
			CR_TRY(check_path(shelf.StreamRoot.View(), file.Path.View()));

			if (!file.MoveSource.IsEmpty())
			{
				CR_TRY(check_path(shelf.StreamRoot.View(), file.MoveSource.View()));
			}
		}
	}

	Array<ShelfSubmitTarget> targets;
	targets.Reserve(files.Size());
	HashMap<String, size_t> index_by_folded;
	HashSet<String> removing_paths;
	HashSet<String> new_paths;
	Array<String> own_move_partners(files.Size());

	Array<String> already_exists;
	Array<String> out_of_date;
	Array<String> half_move;
	Array<String> conflicting_open;
	Array<DepotLockHolder> locked;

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
	CR_TRY_ASSIGN(
		Statement find_own_opened,
		database.Prepare("SELECT PendingChange, Action, MoveSource, MoveTarget "
		                 "FROM Opened WHERE Workspace = ?1 AND FoldedPath = ?2"));

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotShelvedFile& file = files[index];
		ShelfSubmitTarget& target = targets.EmplaceBack();
		target.Folded = FoldPathCase(file.Path.View());
		target.bCaseOnlyMove = IsShelvedCaseOnlyMove(file);
		index_by_folded.Insert(target.Folded, index);

		if (IsRemovingAction(file.Action))
		{
			removing_paths.Insert(target.Folded);
		}
		else if (file.Action == EFileAction::Add || (file.Action == EFileAction::MoveAdd && !target.bCaseOnlyMove))
		{
			new_paths.Insert(target.Folded);
		}

		find_file.Reset();
		CR_TRY(find_file.BindAll(shelf.Stream, target.Folded.View()));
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
			CR_TRY_ASSIGN(const bool is_locked, find_lock.Step());

			if (is_locked && find_lock.GetId<WorkspaceId>(0) != shelf.Workspace)
			{
				DepotLockHolder& holder = locked.EmplaceBack();
				holder.Path = file.Path;
				holder.Workspace = find_lock.GetId<WorkspaceId>(0);
				holder.Since = find_lock.GetUInt64(1);
				holder.WorkspaceName = find_lock.GetText(2);
				holder.User = find_lock.GetId<UserId>(3);
				holder.UserName = find_lock.GetText(4);
			}

			find_lock.Reset();
		}

		find_own_opened.Reset();
		CR_TRY(find_own_opened.BindAll(shelf.Workspace, target.Folded.View()));
		CR_TRY_ASSIGN(const bool own_open, find_own_opened.Step());

		if (own_open)
		{
			const PendingChangeId own_change = find_own_opened.GetId<PendingChangeId>(0);
			const EFileAction own_action = static_cast<EFileAction>(find_own_opened.GetInt64(1));
			const String own_source(find_own_opened.IsColumnNull(2) ? StringView() : find_own_opened.GetText(2));
			const String own_target(find_own_opened.IsColumnNull(3) ? StringView() : find_own_opened.GetText(3));

			if (own_change != change)
			{
				conflicting_open.PushBack(file.Path);
			}
			else if (own_action == EFileAction::MoveDelete && !own_target.IsEmpty())
			{
				own_move_partners[index] = FoldPathCase(own_target.View());
			}
			else if (own_action == EFileAction::MoveAdd && !own_source.IsEmpty())
			{
				const String own_source_folded = FoldPathCase(own_source.View());

				if (own_source_folded != target.Folded)
				{
					own_move_partners[index] = own_source_folded;
				}
			}
		}

		find_own_opened.Reset();
	}

	for (size_t index = 0; index < files.Size(); ++index)
	{
		if (!own_move_partners[index].IsEmpty() && !index_by_folded.Contains(own_move_partners[index]))
		{
			conflicting_open.PushBack(files[index].Path);
		}
	}

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotShelvedFile& file = files[index];
		ShelfSubmitTarget& target = targets[index];

		if (file.Action == EFileAction::MoveAdd && !target.bCaseOnlyMove)
		{
			const String src_folded = FoldPathCase(file.MoveSource.View());
			auto found = index_by_folded.Find(src_folded);

			if (found == index_by_folded.end() || files[found->Value].Action != EFileAction::MoveDelete)
			{
				half_move.PushBack(file.Path);
			}
			else
			{
				target.SourceIndex = found->Value;
			}
		}
		else if (file.Action == EFileAction::MoveDelete)
		{
			const String dst_folded = FoldPathCase(file.MoveTarget.View());
			auto found = index_by_folded.Find(dst_folded);

			if (file.MoveTarget.IsEmpty() || found == index_by_folded.end() || files[found->Value].Action != EFileAction::MoveAdd)
			{
				half_move.PushBack(file.Path);
			}
		}
	}

	HashSet<String> free_ancestors;

	for (size_t index = 0; index < files.Size(); ++index)
	{
		const DepotShelvedFile& file = files[index];
		const ShelfSubmitTarget& target = targets[index];
		const bool new_path = file.Action == EFileAction::Add || (file.Action == EFileAction::MoveAdd && !target.bCaseOnlyMove);

		if (new_path)
		{
			if (target.bLive)
			{
				already_exists.PushBack(file.Path);
			}
			else if (target.Head != file.BaseChange)
			{
				out_of_date.PushBack(file.Path);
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
					CR_TRY(find_file.BindAll(shelf.Stream, ancestor.View()));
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
						shelf.Stream,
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
					already_exists.PushBack(file.Path);
				}
			}

			continue;
		}

		if (!target.bLive || target.Head != file.BaseChange)
		{
			out_of_date.PushBack(file.Path);
		}
	}

	if (!locked.IsEmpty())
	{
		Array<String> paths;

		for (const DepotLockHolder& holder : locked)
		{
			paths.PushBack(holder.Path);
		}

		return DepotError(
				   EErrorCode::LockedByOther,
				   Format("{} of the shelved files are locked by other workspaces: {}", paths.Size(), DescribeLockHolder(locked[0])))
		    .WithPaths(std::move(paths))
		    .WithLockHolders(std::move(locked));
	}

	if (!conflicting_open.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   InUse,
				   "{} of the shelved files are opened in another pending change in workspace {}, {} first",
				   conflicting_open.Size(),
				   shelf.WorkspaceName,
				   conflicting_open[0])
		    .WithPaths(std::move(conflicting_open));
	}

	if (!already_exists.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   AlreadyExists,
				   "{} of the shelved files are added where another submit put a file, {} first",
				   already_exists.Size(),
				   already_exists[0])
		    .WithPaths(std::move(already_exists));
	}

	if (!out_of_date.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   OutOfDate,
				   "{} of the shelved files are behind head, {} first, so unshelve, resolve and reshelve them",
				   out_of_date.Size(),
				   out_of_date[0])
		    .WithPaths(std::move(out_of_date));
	}

	if (!half_move.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(
				   InvalidArgument,
				   "{} of the shelved files are one half of a move without the other, {} first",
				   half_move.Size(),
				   half_move[0])
		    .WithPaths(std::move(half_move));
	}

	{
		CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(database));
		Array<String> missing;
		Array<String> mismatched;

		for (const DepotShelvedFile& file : files)
		{
			if (!HasContent(file.Action))
			{
				continue;
			}

			CR_TRY_ASSIGN(const Optional<ContentRow> row, statements.Find(file.Content));

			if (!row.HasValue() || row->Size != file.Size || !row->bVerified)
			{
				mismatched.PushBack(file.Path);
				continue;
			}

			CR_TRY_ASSIGN(const bool complete, statements.HasEveryChunk(file.Content));

			if (!complete)
			{
				missing.PushBack(file.Path);
			}
		}

		if (!missing.IsEmpty())
		{
			return CR_MAKE_DEPOT_ERROR(
					   MissingChunks,
					   "{} of the shelved files are missing stored chunks, {} first",
					   missing.Size(),
					   missing[0])
			    .WithPaths(std::move(missing));
		}

		if (!mismatched.IsEmpty())
		{
			return CR_MAKE_DEPOT_ERROR(
					   ContentMismatch,
					   "{} of the shelved files have unverified or missing content metadata, {} first",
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
			shelf.Stream,
			user,
			shelf.Workspace,
			shelf.WorkspaceName.View(),
			result.Time,
			description.View(),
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
			database.Prepare("DELETE FROM Opened WHERE Workspace = ?1 AND PendingChange = ?2 AND FoldedPath = ?3"));
		CR_TRY_ASSIGN(Statement remove_lock, database.Prepare("DELETE FROM Locks WHERE File = ?1 AND Workspace = ?2"));
		CR_TRY_ASSIGN(ChunkStagingStatements staging, ChunkStagingStatements::Prepare(database));
		HashSet<ContentHash> made_permanent;

		for (size_t index = 0; index < files.Size(); ++index)
		{
			const DepotShelvedFile& file = files[index];
			const ShelfSubmitTarget& target = targets[index];
			FileId file_id = target.File;

			if (target.bHasFile)
			{
				const bool renames = file.Action == EFileAction::Add || file.Action == EFileAction::MoveAdd;
				update_file.Reset();
				CR_TRY(update_file.BindAll(file_id, file.Path.View(), result.Change, static_cast<int64>(file.Action), renames));
				CR_TRY(update_file.Run());
				remove_lock.Reset();
				CR_TRY(remove_lock.BindAll(file_id, shelf.Workspace));
				CR_TRY(remove_lock.Run());
			}
			else
			{
				insert_file.Reset();
				CR_TRY(insert_file.BindAll(
					shelf.Stream,
					file.Path.View(),
					target.Folded.View(),
					result.Change,
					static_cast<int64>(file.Action)));
				CR_TRY(insert_file.Run());
				file_id = static_cast<FileId>(database.GetLastInsertRowId());
			}

			insert_revision.Reset();
			CR_TRY(insert_revision.BindAll(file_id, result.Change, target.HeadNumber + 1, static_cast<int64>(file.Action)));
			CR_TRY(BindFileType(insert_revision, 5, file.Type));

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
				CR_TRY(insert_revision.BindId(10, targets[target.SourceIndex].File));
			}
			else
			{
				CR_TRY(insert_revision.BindNull(10));
			}

			CR_TRY(insert_revision.Run());

			if (file.Type.KeepHead > 0)
			{
				prune_keep_head.Reset();
				CR_TRY(prune_keep_head.BindAll(file_id, static_cast<int64>(file.Type.KeepHead)));
				CR_TRY(prune_keep_head.Run());
			}

			remove_opened.Reset();
			CR_TRY(remove_opened.BindAll(shelf.Workspace, change, target.Folded.View()));
			CR_TRY(remove_opened.Run());

			if (HasContent(file.Action) && made_permanent.Insert(file.Content))
			{
				CR_TRY(staging.MakePermanent(file.Content));
			}
		}
	}

	{
		CR_TRY_ASSIGN(Statement remove_shelf, database.Prepare("DELETE FROM Shelves WHERE PendingChange = ?1"));
		CR_TRY(remove_shelf.BindId(1, change));
		CR_TRY(remove_shelf.Run());
	}

	{
		CR_TRY_ASSIGN(
			Statement remove_pending,
			database.Prepare("DELETE FROM PendingChanges WHERE Id = ?1 AND NOT EXISTS "
			                 "(SELECT 1 FROM Opened WHERE Workspace = ?2 AND PendingChange = ?1)"));
		CR_TRY(remove_pending.BindAll(change, shelf.Workspace));
		CR_TRY(remove_pending.Run());
	}

	CR_TRY(transaction.Commit());

	return result;
}

} // namespace CR

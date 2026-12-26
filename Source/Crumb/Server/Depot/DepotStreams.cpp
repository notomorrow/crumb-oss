// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Core/Time.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

namespace {


constexpr StringView kMainStreamName = "Main";

} // namespace

DepotResult<DepotRecord> Depot::CreateDepot(StringView name)
{
	CR_TRY(ValidateName("depot", name));
	const String folded = FoldPathCase(name);
	const uint64 now = Depot::NowSeconds();

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));

	{
		CR_TRY_ASSIGN(Statement existing, writer->Prepare("SELECT 1 FROM Depots WHERE FoldedName = ?1"));
		CR_TRY(existing.BindText(1, folded.View()));
		CR_TRY_ASSIGN(const bool found, existing.Step());

		if (found)
		{
			return CR_MAKE_DEPOT_ERROR(AlreadyExists, "A depot called {} exists", name);
		}
	}

	DepotRecord record;
	record.Name = name;
	record.CreatedTime = now;

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer->Prepare("INSERT INTO Depots (Name, FoldedName, CreatedTime) VALUES (?1, ?2, ?3)"));
		CR_TRY(insert.BindAll(name, folded.View(), now));
		CR_TRY(insert.Run());
		record.Id = static_cast<DepotId>(writer->GetLastInsertRowId());
	}

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer->Prepare("INSERT INTO Streams (Depot, Name, FoldedName, Parent, CreatedChange, State, CreatedTime) "
			                "VALUES (?1, ?2, ?3, NULL, 0, 0, ?4)"));
		CR_TRY(insert.BindAll(record.Id, kMainStreamName, FoldPathCase(kMainStreamName).View(), now));
		CR_TRY(insert.Run());
		record.MainStream = static_cast<StreamId>(writer->GetLastInsertRowId());
	}

	CR_TRY(transaction.Commit());

	return record;
}

DepotResult<Array<DepotRecord>> Depot::ListDepots()
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare("SELECT d.Id, d.Name, d.CreatedTime, "
		                "(SELECT s.Id FROM Streams s WHERE s.Depot = d.Id AND s.FoldedName = ?1) "
		                "FROM Depots d ORDER BY d.FoldedName"));
	CR_TRY(statement.BindText(1, FoldPathCase(kMainStreamName).View()));
	Array<DepotRecord> depots;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		DepotRecord& record = depots.EmplaceBack();
		record.Id = statement.GetId<DepotId>(0);
		record.Name = statement.GetText(1);
		record.CreatedTime = statement.GetUInt64(2);
		record.MainStream = statement.IsColumnNull(3) ? StreamId{} : statement.GetId<StreamId>(3);
	}

	return depots;
}

DepotResult<DepotStream> Depot::FindStream(StringView root)
{
	const bool has_prefix = root.StartsWith("//");
	const StringView rest = has_prefix ? root.Substring(2) : StringView();
	const size_t slash = rest.Find('/');

	if (!has_prefix || slash == kInvalidIndex)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "'{}' is not a stream root such as //Depot/Main", root);
	}

	const StringView depot_name = rest.Substring(0, slash);
	const StringView stream_name = rest.Substring(slash + 1);
	CR_TRY(ValidateName("depot", depot_name));
	CR_TRY(ValidateName("stream", stream_name));

	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare(Format("{}WHERE d.FoldedName = ?1 AND s.FoldedName = ?2", kStreamSelect).View()));
	CR_TRY(statement.BindAll(FoldPathCase(depot_name).View(), FoldPathCase(stream_name).View()));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no stream {}", root);
	}

	return ReadStreamRow(statement);
}

DepotResult<DepotStream> Depot::GetStream(StreamId stream)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();

	return ReadStream(reader.Get(), stream);
}

DepotResult<Array<DepotStream>> Depot::ListStreams(Optional<DepotId> depot)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare(
			Format("{}WHERE ?1 IS NULL OR s.Depot = ?1 ORDER BY d.FoldedName, s.FoldedName", kStreamSelect).View()));

	if (depot.HasValue())
	{
		CR_TRY(statement.BindId(1, *depot));
	}

	Array<DepotStream> streams;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		streams.PushBack(ReadStreamRow(statement));
	}

	return streams;
}

DepotResult<DepotCreatedStream> Depot::CreateStream(
	UserId user,
	StringView root,
	StringView parent_root,
	Optional<ChangeId> at_change,
	StringView description)
{
	const bool has_prefix = root.StartsWith("//");
	const StringView rest = has_prefix ? root.Substring(2) : StringView();
	const size_t slash = rest.Find('/');

	if (!has_prefix || slash == kInvalidIndex)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "'{}' is not a stream root such as //Depot/Dev", root);
	}

	const StringView depot_name = rest.Substring(0, slash);
	const StringView stream_name = rest.Substring(slash + 1);
	CR_TRY(ValidateName("depot", depot_name));
	CR_TRY(ValidateName("stream", stream_name));
	const String folded_depot = FoldPathCase(depot_name);
	const String folded_stream = FoldPathCase(stream_name);

	CR_TRY_ASSIGN(const DepotStream parent, FindStream(parent_root));

	if (parent.State == EStreamState::Closed)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Parent stream {} is closed", parent.Root);
	}

	struct SourceEntry
	{
		DepotRevision Revision;
		String FoldedPath;
	};

	Array<SourceEntry> source_files;
	const bool fixed_change = at_change.HasValue() && *at_change != kNewestChange;

	if (fixed_change)
	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY_ASSIGN(Statement next_stmt, reader->Prepare("SELECT NextChange FROM Server WHERE Key = 1"));
		CR_TRY_ASSIGN(const bool found, next_stmt.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "The database has no change counter");
		}

		const ChangeId latest = ChangeId(static_cast<uint64>(next_stmt.GetInt64(0)) - 1);

		if (*at_change > latest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", *at_change, latest);
		}

		const String sql = BuildFilesAtQuery(false, false);
		CR_TRY_ASSIGN(Statement list, reader->Prepare(sql.View()));
		String last_folded;

		while (true)
		{
			list.Reset();
			CR_TRY(list.BindAll(parent.Id, *at_change, last_folded.View(), kListPageSize));
			size_t page_count = 0;

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, list.Step());

				if (!has_row)
				{
					break;
				}

				SourceEntry& entry = source_files.EmplaceBack();
				ReadRevisionRow(list, entry.Revision);
				entry.FoldedPath = list.GetText(kRevisionFoldedPathColumn);
				last_folded = entry.FoldedPath;
				++page_count;
			}

			if (page_count < kListPageSize)
			{
				break;
			}
		}
	}

	const uint64 now = Depot::NowSeconds();
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	Database& database = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));

	DepotId depot_id = {};

	{
		CR_TRY_ASSIGN(Statement find_depot, database.Prepare("SELECT Id FROM Depots WHERE FoldedName = ?1"));
		CR_TRY(find_depot.BindText(1, folded_depot.View()));
		CR_TRY_ASSIGN(const bool found, find_depot.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no depot {}", depot_name);
		}

		depot_id = find_depot.GetId<DepotId>(0);
	}

	{
		CR_TRY_ASSIGN(Statement existing, database.Prepare("SELECT 1 FROM Streams WHERE Depot = ?1 AND FoldedName = ?2"));
		CR_TRY(existing.BindAll(depot_id, folded_stream.View()));
		CR_TRY_ASSIGN(const bool found, existing.Step());

		if (found)
		{
			return CR_MAKE_DEPOT_ERROR(AlreadyExists, "Stream {} already exists", root);
		}
	}

	ChangeId latest = {};

	{
		CR_TRY_ASSIGN(Statement next_stmt, database.Prepare("SELECT NextChange FROM Server WHERE Key = 1"));
		CR_TRY_ASSIGN(const bool found, next_stmt.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "The database has no change counter");
		}

		latest = ChangeId(static_cast<uint64>(next_stmt.GetInt64(0)) - 1);
	}

	const ChangeId source_change = fixed_change ? *at_change : latest;

	if (source_change > latest)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", source_change, latest);
	}

	if (!fixed_change)
	{
		const String sql = BuildFilesAtQuery(false, false);
		CR_TRY_ASSIGN(Statement list, database.Prepare(sql.View()));
		String last_folded;

		while (true)
		{
			list.Reset();
			CR_TRY(list.BindAll(parent.Id, source_change, last_folded.View(), kListPageSize));
			size_t page_count = 0;

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, list.Step());

				if (!has_row)
				{
					break;
				}

				SourceEntry& entry = source_files.EmplaceBack();
				ReadRevisionRow(list, entry.Revision);
				entry.FoldedPath = list.GetText(kRevisionFoldedPathColumn);
				last_folded = entry.FoldedPath;
				++page_count;
			}

			if (page_count < kListPageSize)
			{
				break;
			}
		}
	}

	ChangeId branch_change = {};

	{
		CR_TRY_ASSIGN(Statement take_change, database.Prepare("SELECT NextChange FROM Server WHERE Key = 1"));
		CR_TRY_ASSIGN(const bool found, take_change.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(Internal, "The database has no change counter");
		}

		branch_change = take_change.GetId<ChangeId>(0);
		take_change.Reset();
		CR_TRY_ASSIGN(Statement bump, database.Prepare("UPDATE Server SET NextChange = ?1 WHERE Key = 1"));
		CR_TRY(bump.BindId(1, ChangeId(static_cast<uint64>(branch_change) + 1)));
		CR_TRY(bump.Run());
	}

	StreamId stream_id = {};

	{
		CR_TRY_ASSIGN(
			Statement insert_stream,
			database.Prepare("INSERT INTO Streams (Depot, Name, FoldedName, Parent, CreatedChange, State, CreatedTime) "
			                 "VALUES (?1, ?2, ?3, ?4, ?5, 0, ?6)"));
		CR_TRY(insert_stream.BindAll(depot_id, stream_name, folded_stream.View(), parent.Id, branch_change, now));
		CR_TRY(insert_stream.Run());
		stream_id = static_cast<StreamId>(database.GetLastInsertRowId());
	}

	const String desc_text = description.Trimmed().IsEmpty()
		? Format("Branched {} from {}@{}", root, parent.Root, source_change)
		: String(description);

	{
		CR_TRY_ASSIGN(
			Statement insert_change,
			database.Prepare("INSERT INTO Changes (Id, Stream, User, Workspace, WorkspaceName, Time, Description, SubmitKey) "
			                 "VALUES (?1, ?2, ?3, NULL, '', ?4, ?5, NULL)"));
		CR_TRY(insert_change.BindAll(branch_change, stream_id, user, now, desc_text.View()));
		CR_TRY(insert_change.Run());
	}

	CR_TRY_ASSIGN(
		Statement insert_file,
		database.Prepare("INSERT INTO Files (Stream, Path, FoldedPath, HeadChange, HeadAction) "
		                 "VALUES (?1, ?2, ?3, ?4, ?5)"));
	CR_TRY_ASSIGN(
		Statement insert_revision,
		database.Prepare("INSERT INTO Revisions (File, Change, Number, Action, TypeBase, TypeFlags, KeepHead, "
		                 "Content, Size, SourceFile) VALUES (?1, ?2, 1, ?3, ?4, ?5, ?6, ?7, ?8, ?9)"));
	CR_TRY_ASSIGN(
		Statement insert_integration,
		database.Prepare("INSERT INTO Integrations (TargetFile, TargetChange, SourceFile, SourceFirstChange, "
		                 "SourceLastChange, How) VALUES (?1, ?2, ?3, 1, ?4, 0)"));

	for (const SourceEntry& entry : source_files)
	{
		const DepotRevision& source = entry.Revision;
		insert_file.Reset();
		CR_TRY(insert_file.BindAll(
			stream_id,
			source.Path.View(),
			entry.FoldedPath.View(),
			branch_change,
			static_cast<int64>(EFileAction::Branch)));
		CR_TRY(insert_file.Run());
		const FileId new_file = static_cast<FileId>(database.GetLastInsertRowId());

		insert_revision.Reset();
		CR_TRY(insert_revision.BindAll(new_file, branch_change, static_cast<int64>(EFileAction::Branch)));
		CR_TRY(BindFileType(insert_revision, 4, source.Type));

		if (!source.Content.IsZero())
		{
			CR_TRY(insert_revision.BindBlob(7, HashBlob(source.Content)));
		}
		else
		{
			CR_TRY(insert_revision.BindNull(7));
		}

		CR_TRY(insert_revision.BindUInt64(8, source.Size));
		CR_TRY(insert_revision.BindId(9, source.File));
		CR_TRY(insert_revision.Run());

		insert_integration.Reset();
		CR_TRY(insert_integration.BindAll(new_file, branch_change, source.File, source.Change));
		CR_TRY(insert_integration.Run());
	}

	CR_TRY_ASSIGN(const DepotStream created_stream, ReadStream(database, stream_id));
	CR_TRY(transaction.Commit());

	DepotCreatedStream result;
	result.Stream = created_stream;
	result.Change = branch_change;
	result.FileCount = source_files.Size();

	return result;
}

DepotResult<DepotStream> Depot::CloseStream(StringView root)
{
	CR_TRY_ASSIGN(DepotStream existing, FindStream(root));

	if (EqualsIgnoreAsciiCase(existing.Name.View(), kMainStreamName))
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The Main stream {} can't be closed", existing.Root);
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(Statement update, writer->Prepare("UPDATE Streams SET State = ?2 WHERE Id = ?1"));
	CR_TRY(update.BindAll(existing.Id, static_cast<int64>(EStreamState::Closed)));
	CR_TRY(update.Run());
	CR_TRY(transaction.Commit());
	existing.State = EStreamState::Closed;

	return existing;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

#include <algorithm>
#include <limits>

namespace CR {

using namespace DepotDetail;

namespace {

constexpr StringView kChangeSelect = "SELECT c.Id, c.Stream, c.User, u.Name, c.Workspace, c.WorkspaceName, c.Time, "
									 "c.Description, iif(?9, (SELECT COUNT(*) FROM Revisions r WHERE r.Change = c.Id), 0), "
									 "'//' || d.Name || '/' || s.Name "
									 "FROM Changes c JOIN Users u ON u.Id = c.User JOIN Streams s ON s.Id = c.Stream "
									 "JOIN Depots d ON d.Id = s.Depot ";

DepotChange ReadChangeRow(const Statement& statement)
{
	DepotChange record;
	record.Id = statement.GetId<ChangeId>(0);
	record.Stream = statement.GetId<StreamId>(1);
	record.User = statement.GetId<UserId>(2);
	record.UserName = statement.GetText(3);
	record.Workspace = statement.IsColumnNull(4) ? WorkspaceId{} : statement.GetId<WorkspaceId>(4);
	record.WorkspaceName = statement.GetText(5);
	record.Time = statement.GetUInt64(6);
	record.Description = statement.GetText(7);
	record.NumFiles = statement.GetUInt64(8);
	record.StreamRoot = statement.GetText(9);

	return record;
}

DepotResult<ChangeId> ReadLatestChange(Database& database)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare("SELECT NextChange - 1 FROM Server WHERE Key = 1"));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "The database has no change counter");
	}

	return statement.GetId<ChangeId>(0);
}

DepotResult<FileId> FindFileId(Database& database, StreamId stream, StringView path)
{
	CR_TRY_ASSIGN(const String folded, ValidateAndFoldPath(path));
	CR_TRY_ASSIGN(Statement statement, database.Prepare("SELECT Id FROM Files WHERE Stream = ?1 AND FoldedPath = ?2"));
	CR_TRY(statement.BindAll(stream, folded.View()));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no file {} in the stream", path);
	}

	return statement.GetId<FileId>(0);
}

template <typename OnLast>
DepotResult<> ReadRevisionPage(Statement& statement, Array<DepotRevision>& page, OnLast&& on_last)
{
	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			return {};
		}

		ReadRevisionRow(statement, page.EmplaceBack());
		on_last(statement);
	}
}

} // namespace

DepotResult<ChangeId> Depot::GetLatestChange()
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();

	return ReadLatestChange(reader.Get());
}

DepotResult<ChangeId> Depot::ForEachFileAt(
	StreamId stream,
	Optional<ChangeId> change,
	const DepotFileFilter& filter,
	DepotRevisionCallback on_file,
	bool include_deleted)
{
	CR_TRY(ValidateFilter(filter));
	ChangeId target = {};

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY(ReadStream(reader.Get(), stream));
		CR_TRY_ASSIGN(const ChangeId latest, ReadLatestChange(reader.Get()));
		target = change.HasValue() && *change != Depot::kNewestChange ? *change : latest;

		if (target > latest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", target, latest);
		}
	}

	const CompiledFileFilter compiled(filter);

	if (compiled.IsExactOnly())
	{
		const Array<StringView> exact_paths = compiled.GetSortedExactPaths();
		const String sql = BuildExactFileAtQuery(include_deleted);
		Array<DepotRevision> page;

		for (size_t start = 0; start < exact_paths.Size(); start += kListPageSize)
		{
			page.Clear();
			const size_t end = std::min(exact_paths.Size(), start + kListPageSize);

			{
				DatabasePool::ReaderAccess reader = mPool.AcquireReader();
				CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
				CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));

				for (size_t index = start; index < end; ++index)
				{
					statement.Reset();
					CR_TRY(statement.BindAll(stream, target, exact_paths[index]));
					CR_TRY_ASSIGN(const bool has_row, statement.Step());

					if (has_row)
					{
						ReadRevisionRow(statement, page.EmplaceBack());
					}
				}
			}

			for (const DepotRevision& revision : page)
			{
				CR_TRY(on_file(revision));
			}
		}

		return target;
	}

	const String prefix = GetFilterFolderPrefix(filter);
	const String prefix_end = prefix.IsEmpty() ? String() : GetFolderPrefixEnd(prefix.View());
	const String sql = BuildFilesAtQuery(!prefix.IsEmpty(), include_deleted);
	Array<DepotRevision> page;
	Array<bool> taken;
	String last_folded = prefix;

	while (true)
	{
		page.Clear();
		taken.Clear();

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();
			CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));
			CR_TRY(statement.BindAll(stream, target, last_folded.View(), kListPageSize));

			if (!prefix.IsEmpty())
			{
				CR_TRY(statement.BindText(5, prefix_end.View()));
			}
			CR_TRY(ReadRevisionPage(statement, page, [&](const Statement& row) {
				last_folded = row.GetText(kRevisionFoldedPathColumn);
				taken.PushBack(compiled.Takes(last_folded.View()));
			}));
		}

		for (size_t index = 0; index < page.Size(); ++index)
		{
			if (taken[index])
			{
				CR_TRY(on_file(page[index]));
			}
		}

		if (page.Size() < kListPageSize)
		{
			return target;
		}
	}
}

DepotResult<> Depot::ForEachFileChanged(
	StreamId stream,
	ChangeId from,
	ChangeId to,
	const DepotFileFilter& filter,
	DepotRevisionCallback on_file)
{
	CR_TRY(ValidateFilter(filter));

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY(ReadStream(reader.Get(), stream));
		CR_TRY_ASSIGN(const ChangeId latest, ReadLatestChange(reader.Get()));

		if (to == kNewestChange)
		{
			to = latest;
		}

		if (to > latest || from > latest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", to > latest ? to : from, latest);
		}
	}

	if (from >= to)
	{
		return {};
	}

	const CompiledFileFilter compiled(filter);
	const String sql = BuildFilesChangedQuery();
	Array<DepotRevision> page;
	Array<bool> taken;
	ChangeId last_change = from;
	FileId last_file = {};

	while (true)
	{
		page.Clear();
		taken.Clear();

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();
			CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));
			CR_TRY(statement.BindAll(stream, from, to, last_change, last_file, kListPageSize));
			CR_TRY(ReadRevisionPage(statement, page, [&](const Statement& row) {
				last_change = row.GetId<ChangeId>(2);
				last_file = row.GetId<FileId>(0);
				taken.PushBack(compiled.Takes(row.GetText(kRevisionFoldedPathColumn)));
			}));
		}

		for (size_t index = 0; index < page.Size(); ++index)
		{
			if (taken[index])
			{
				CR_TRY(on_file(page[index]));
			}
		}

		if (page.Size() < kListPageSize)
		{
			return {};
		}
	}
}

DepotResult<> Depot::ForEachFileBetween(
	StreamId stream,
	ChangeId from,
	ChangeId to,
	const DepotFileFilter& filter,
	EDepotFileOrder order,
	DepotRevisionCallback on_file)
{
	CR_TRY(ValidateFilter(filter));

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY(ReadStream(reader.Get(), stream));
		CR_TRY_ASSIGN(const ChangeId latest, ReadLatestChange(reader.Get()));
		from = from == kNewestChange ? latest : from;
		to = to == kNewestChange ? latest : to;

		if (to > latest || from > latest)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", to > latest ? to : from, latest);
		}
	}

	if (from == to)
	{
		return {};
	}

	const CompiledFileFilter compiled(filter);
	const ChangeId low = from < to ? from : to;
	const ChangeId high = from < to ? to : from;
	const bool backwards = to < from;
	Array<DepotRevision> page;
	Array<bool> taken;

	auto finish_row = [&](const Statement& row, DepotRevision& revision) {
		if (row.IsColumnNull(2))
		{
			revision.Change = to;
			revision.Number = 0;
			revision.Action = EFileAction::Delete;
			revision.Type = FileType();
			revision.Content = ContentHash();
			revision.Size = 0;
		}

		taken.PushBack(compiled.Takes(row.GetText(kRevisionFoldedPathColumn)));
	};

	if (order == EDepotFileOrder::ByFoldedPath)
	{
		if (compiled.IsExactOnly())
		{
			const Array<StringView> exact_paths = compiled.GetSortedExactPaths();
			const String sql = BuildExactFileBetweenQuery();

			for (size_t start = 0; start < exact_paths.Size(); start += kListPageSize)
			{
				page.Clear();
				const size_t end = std::min(exact_paths.Size(), start + kListPageSize);

				{
					DatabasePool::ReaderAccess reader = mPool.AcquireReader();
					CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
					CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));

					for (size_t index = start; index < end; ++index)
					{
						statement.Reset();
						CR_TRY(statement.BindAll(stream, exact_paths[index], low, high, to));
						CR_TRY_ASSIGN(const bool has_row, statement.Step());

						if (has_row)
						{
							DepotRevision& revision = page.EmplaceBack();
							ReadRevisionRow(statement, revision);

							if (statement.IsColumnNull(2))
							{
								revision.Change = to;
								revision.Number = 0;
								revision.Action = EFileAction::Delete;
								revision.Type = FileType();
								revision.Content = ContentHash();
								revision.Size = 0;
							}
						}
					}
				}

				for (const DepotRevision& revision : page)
				{
					CR_TRY(on_file(revision));
				}
			}

			return {};
		}

		const String prefix = GetFilterFolderPrefix(filter);
		const String prefix_end = prefix.IsEmpty() ? String() : GetFolderPrefixEnd(prefix.View());
		const String sql = BuildFilesBetweenQuery(!prefix.IsEmpty());
		String last_folded = prefix;

		while (true)
		{
			page.Clear();
			taken.Clear();

			{
				DatabasePool::ReaderAccess reader = mPool.AcquireReader();
				CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));
				CR_TRY(statement.BindAll(stream, last_folded.View(), low, high, to, kListPageSize));

				if (!prefix.IsEmpty())
				{
					CR_TRY(statement.BindText(7, prefix_end.View()));
				}

				CR_TRY(ReadRevisionPage(statement, page, [&](const Statement& row) {
					last_folded = row.GetText(kRevisionFoldedPathColumn);
					finish_row(row, page.Back());
				}));
			}

			for (size_t index = 0; index < page.Size(); ++index)
			{
				if (taken[index])
				{
					CR_TRY(on_file(page[index]));
				}
			}

			if (page.Size() < kListPageSize)
			{
				return {};
			}
		}
	}

	const String sql = BuildFilesChangedQuery();
	const String earlier_sql = Format(
		"SELECT {} FROM Files f JOIN Revisions r ON r.File = f.Id WHERE f.Id = ?1 AND r.Change <= ?2 "
		"ORDER BY r.Change DESC LIMIT 1",
		kRevisionColumns);
	ChangeId last_change = low;
	FileId last_file = {};

	while (true)
	{
		page.Clear();
		taken.Clear();

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();
			CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));
			CR_TRY(statement.BindAll(stream, low, high, last_change, last_file, kListPageSize));
			CR_TRY(ReadRevisionPage(statement, page, [&](const Statement& row) {
				last_change = row.GetId<ChangeId>(2);
				last_file = row.GetId<FileId>(0);
				taken.PushBack(compiled.Takes(row.GetText(kRevisionFoldedPathColumn)));
			}));

			if (backwards)
			{
				CR_TRY_ASSIGN(Statement earlier, reader->Prepare(earlier_sql.View()));

				for (size_t index = 0; index < page.Size(); ++index)
				{
					if (!taken[index])
					{
						continue;
					}

					DepotRevision& revision = page[index];
					earlier.Reset();
					CR_TRY(earlier.BindAll(revision.File, to));
					CR_TRY_ASSIGN(const bool found, earlier.Step());

					if (found)
					{
						ReadRevisionRow(earlier, revision);
					}
					else
					{
						revision.Change = to;
						revision.Number = 0;
						revision.Action = EFileAction::Delete;
						revision.Type = FileType();
						revision.Content = ContentHash();
						revision.Size = 0;
					}

					earlier.Reset();
				}
			}
		}

		for (size_t index = 0; index < page.Size(); ++index)
		{
			if (taken[index])
			{
				CR_TRY(on_file(page[index]));
			}
		}

		if (page.Size() < kListPageSize)
		{
			return {};
		}
	}
}

bool MatchesChangeFilter(const DepotChange& record, const DepotChangeFilter* filter)
{
	if (filter == nullptr)
	{
		return true;
	}

	if (!filter->UserName.IsEmpty() && !EqualsIgnoreAsciiCase(record.UserName.View(), filter->UserName))
	{
		return false;
	}

	if (!filter->WorkspaceName.IsEmpty() && !EqualsIgnoreAsciiCase(record.WorkspaceName.View(), filter->WorkspaceName))
	{
		return false;
	}

	if (filter->AfterTime != 0 && record.Time < filter->AfterTime)
	{
		return false;
	}

	if (filter->BeforeTime != 0 && record.Time > filter->BeforeTime)
	{
		return false;
	}

	if (!filter->DescriptionFilter.IsEmpty())
	{
		const String haystack = FoldPathCase(record.Description.View());
		const String needle = FoldPathCase(filter->DescriptionFilter);

		if (!haystack.View().Contains(needle.View()))
		{
			return false;
		}
	}

	return true;
}

DepotResult<Array<DepotChange>> Depot::GetChanges(
	StreamId stream,
	const DepotFileFilter& filter,
	uint32 max_changes,
	Optional<ChangeId> before,
	const DepotChangeFilter* change_filter)
{
	CR_TRY(ValidateFilter(filter));
	Array<DepotChange> changes;
	const bool filtered = filter.pView != nullptr || !filter.Patterns.IsEmpty();
	const CompiledFileFilter compiled(filter);
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
	CR_TRY(ReadStream(reader.Get(), stream));
	CR_TRY_ASSIGN(
		Statement select,
		reader->Prepare(Format("{}WHERE c.Stream = ?1 AND (?2 IS NULL OR c.Id < ?2) ORDER BY c.Id DESC", kChangeSelect)
		                    .View()));
	CR_TRY(select.BindId(1, stream));
	CR_TRY(select.BindInt64(9, 1));

	if (before.HasValue())
	{
		CR_TRY(select.BindId(2, *before));
	}

	CR_TRY_ASSIGN(
		Statement files,
		reader->Prepare("SELECT f.FoldedPath FROM Revisions r JOIN Files f ON f.Id = r.File WHERE r.Change = ?1"));

	while (max_changes == kAllRows || changes.Size() < max_changes)
	{
		CR_TRY_ASSIGN(const bool has_row, select.Step());

		if (!has_row)
		{
			break;
		}

		DepotChange record = ReadChangeRow(select);

		if (!MatchesChangeFilter(record, change_filter))
		{
			continue;
		}

		bool touches = !filtered;

		if (filtered)
		{
			files.Reset();
			CR_TRY(files.BindId(1, record.Id));

			while (!touches)
			{
				CR_TRY_ASSIGN(const bool has_file, files.Step());

				if (!has_file)
				{
					break;
				}

				touches = compiled.Takes(files.GetText(0));
			}

			files.Reset();
		}

		if (touches)
		{
			changes.PushBack(std::move(record));
		}
	}

	return changes;
}

DepotResult<DepotChange> Depot::UpdateChangeDescription(
	ChangeId change,
	UserId user,
	bool is_admin,
	StringView description)
{
	if (description.Trimmed().IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A submitted change needs a description");
	}

	if (description.Size() > 64 * 1024)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A change's description is at most 65536 bytes");
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(Statement select, writer->Prepare(Format("{}WHERE c.Id = ?1", kChangeSelect).View()));
	CR_TRY(select.BindId(1, change));
	CR_TRY(select.BindInt64(9, 1));
	CR_TRY_ASSIGN(const bool found, select.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}", change);
	}

	DepotChange record = ReadChangeRow(select);
	select.Reset();

	if (record.User != user && !is_admin)
	{
		return CR_MAKE_DEPOT_ERROR(
			PermissionDenied,
			"Only {} or an admin can edit change {}'s description",
			record.UserName,
			change);
	}

	{
		CR_TRY_ASSIGN(Statement update, writer->Prepare("UPDATE Changes SET Description = ?2 WHERE Id = ?1"));
		CR_TRY(update.BindAll(change, description));
		CR_TRY(update.Run());
	}

	record.Description = description;
	CR_TRY(transaction.Commit());

	return record;
}

DepotResult<DepotChange> Depot::DescribeChangeHeader(ChangeId change, bool count_files)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Statement statement, reader->Prepare(Format("{}WHERE c.Id = ?1", kChangeSelect).View()));
	CR_TRY(statement.BindId(1, change));
	CR_TRY(statement.BindInt64(9, count_files ? 1 : 0));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}", change);
	}

	return ReadChangeRow(statement);
}

DepotResult<DepotChange> Depot::DescribeChange(ChangeId change, DepotRevisionCallback on_file)
{
	CR_TRY_ASSIGN(const DepotChange record, DescribeChangeHeader(change, true));

	if (!on_file)
	{
		return record;
	}

	const String sql = Format(
		"SELECT {}, sf.Path FROM Revisions r JOIN Files f ON f.Id = r.File "
		"LEFT JOIN Files sf ON sf.Id = r.SourceFile WHERE r.Change = ?1 AND r.File > ?2 "
		"ORDER BY r.File LIMIT ?3",
		kRevisionColumns);
	Array<DepotRevision> page;
	FileId last_file = {};

	while (true)
	{
		page.Clear();

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();
			CR_TRY_ASSIGN(Statement statement, reader->Prepare(sql.View()));
			CR_TRY(statement.BindAll(change, last_file, kListPageSize));
			CR_TRY(ReadRevisionPage(statement, page, [&](const Statement& row) {
				last_file = row.GetId<FileId>(0);

				if (!row.IsColumnNull(11))
				{
					page.Back().SourcePath = row.GetText(11);
				}
			}));
		}

		for (const DepotRevision& revision : page)
		{
			CR_TRY(on_file(revision));
		}

		if (page.Size() < kListPageSize)
		{
			return record;
		}
	}
}

DepotResult<Array<DepotLogEntry>> Depot::GetFileLog(
	StreamId stream,
	StringView path,
	uint32 max_revisions,
	Optional<ChangeId> up_to)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
	CR_TRY_ASSIGN(const ChangeId newest, ReadLatestChange(reader.Get()));
	const bool bounded = up_to.HasValue() && *up_to != kNewestChange;

	if (bounded && *up_to > newest)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", *up_to, newest);
	}

	CR_TRY_ASSIGN(const FileId file, FindFileId(reader.Get(), stream, path));
	CR_TRY_ASSIGN(
		Statement revisions,
		reader->Prepare(Format("SELECT {}, sf.Path FROM Files f JOIN Revisions r ON r.File = f.Id "
		                       "LEFT JOIN Files sf ON sf.Id = r.SourceFile WHERE f.Id = ?1 "
		                       "AND r.Change <= ?3 ORDER BY r.Change DESC LIMIT ?2",
		                       kRevisionColumns)
		                    .View()));
	CR_TRY(revisions.BindId(1, file));
	CR_TRY(revisions.BindInt64(2, max_revisions == kAllRows ? int64(-1) : int64(max_revisions)));
	CR_TRY(revisions.BindInt64(3, bounded ? static_cast<int64>(*up_to) : std::numeric_limits<int64>::max()));
	CR_TRY_ASSIGN(Statement header, reader->Prepare(Format("{}WHERE c.Id = ?1", kChangeSelect).View()));
	Array<DepotLogEntry> entries;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, revisions.Step());

		if (!has_row)
		{
			break;
		}

		DepotLogEntry& entry = entries.EmplaceBack();
		ReadRevisionRow(revisions, entry.Revision);

		if (!revisions.IsColumnNull(11))
		{
			entry.Revision.SourcePath = revisions.GetText(11);
		}
		header.Reset();
		CR_TRY(header.BindId(1, entry.Revision.Change));
		CR_TRY(header.BindInt64(9, 0));
		CR_TRY_ASSIGN(const bool found, header.Step());

		if (found)
		{
			entry.Change = ReadChangeRow(header);
		}
	}

	return entries;
}

DepotResult<DepotRevision> Depot::ResolveRevision(StreamId stream, StringView path, const RevisionSelector& selector)
{
	if (selector.Is<RevisionHave>() || selector.Is<RevisionShelf>() || selector.Is<RevisionNone>())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The depot can't resolve #have, #none or a shelf for {}", path);
	}

	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
	CR_TRY_ASSIGN(const FileId file, FindFileId(reader.Get(), stream, path));
	Statement statement;

	if (selector.Is<RevisionAtChange>())
	{
		CR_TRY_ASSIGN(
			statement,
			reader->Prepare(Format("SELECT {} FROM Files f JOIN Revisions r ON r.File = f.Id "
			                       "WHERE f.Id = ?1 AND r.Change <= ?2 ORDER BY r.Change DESC LIMIT 1",
			                       kRevisionColumns)
			                    .View()));
		CR_TRY(statement.BindAll(file, selector.Get<RevisionAtChange>().Change));
	}
	else if (selector.Is<RevisionNumber>())
	{
		CR_TRY_ASSIGN(
			statement,
			reader->Prepare(Format("SELECT {} FROM Files f JOIN Revisions r ON r.File = f.Id "
			                       "WHERE f.Id = ?1 AND r.Number = ?2",
			                       kRevisionColumns)
			                    .View()));
		CR_TRY(statement.BindAll(file, selector.Get<RevisionNumber>().Number));
	}
	else
	{
		CR_TRY_ASSIGN(
			statement,
			reader->Prepare(Format("SELECT {} FROM Files f JOIN Revisions r ON r.File = f.Id AND r.Change = f.HeadChange "
			                       "WHERE f.Id = ?1",
			                       kRevisionColumns)
			                    .View()));
		CR_TRY(statement.BindId(1, file));
	}

	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "{} has no such revision", path);
	}

	DepotRevision revision;
	ReadRevisionRow(statement, revision);

	if (IsRemovingAction(revision.Action))
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "{} is deleted at change {}", path, revision.Change);
	}

	return revision;
}

} // namespace CR

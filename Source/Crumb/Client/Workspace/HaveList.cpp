// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/HaveList.hpp>

#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/Memory.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <algorithm>
#include <utility>

namespace CR {

namespace {

constexpr StringView kSchemaSteps[] = {
	R"(CREATE TABLE Meta (Key TEXT PRIMARY KEY NOT NULL, Value INTEGER NOT NULL) WITHOUT ROWID;
INSERT INTO Meta (Key, Value) VALUES ('BaseChange', 0);
CREATE TABLE Have (
	FoldedPath TEXT PRIMARY KEY NOT NULL,
	Path TEXT NOT NULL,
	Change INTEGER NOT NULL,
	ContentId BLOB NOT NULL,
	Size INTEGER NOT NULL,
	WriteTime INTEGER NOT NULL,
	TypeBase INTEGER NOT NULL,
	TypeFlags INTEGER NOT NULL,
	KeepHead INTEGER NOT NULL) WITHOUT ROWID;
CREATE TABLE Opened (
	FoldedPath TEXT PRIMARY KEY NOT NULL,
	Path TEXT NOT NULL,
	Action INTEGER NOT NULL,
	BaseChange INTEGER NOT NULL,
	TypeBase INTEGER NOT NULL,
	TypeFlags INTEGER NOT NULL,
	KeepHead INTEGER NOT NULL,
	PendingChange INTEGER NOT NULL) WITHOUT ROWID;)",
	R"(ALTER TABLE Opened ADD COLUMN MoveSource TEXT NOT NULL DEFAULT '';
ALTER TABLE Opened ADD COLUMN MoveTarget TEXT NOT NULL DEFAULT '';
ALTER TABLE Opened ADD COLUMN NeedsResolve INTEGER NOT NULL DEFAULT 0;
ALTER TABLE Opened ADD COLUMN Locked INTEGER NOT NULL DEFAULT 0;
ALTER TABLE Opened ADD COLUMN HeadChange INTEGER NOT NULL DEFAULT 0;
CREATE TABLE Text (Key TEXT PRIMARY KEY NOT NULL, Value TEXT NOT NULL) WITHOUT ROWID;)",
	R"(ALTER TABLE Have ADD COLUMN StoredSize INTEGER NOT NULL DEFAULT 0;
ALTER TABLE Have ADD COLUMN OffBase INTEGER NOT NULL DEFAULT 0;
UPDATE Have SET StoredSize = Size WHERE StoredSize = 0;)",
};

constexpr StringView kHaveColumns =
	"FoldedPath, Path, Change, ContentId, Size, WriteTime, TypeBase, TypeFlags, KeepHead, StoredSize, OffBase";
constexpr StringView kOpenedColumns = "FoldedPath, Path, Action, BaseChange, TypeBase, TypeFlags, KeepHead, "
									  "PendingChange, MoveSource, MoveTarget, NeedsResolve, Locked, HeadChange";

Result<FileType> ReadType(const Statement& statement, int32 column)
{
	const int64 base = statement.GetInt64(column);
	const int64 flags = statement.GetInt64(column + 1);
	const int64 keep_head = statement.GetInt64(column + 2);

	if (base < 0 ||
	    base > static_cast<int64>(EFileTypeBase::Binary) ||
	    (static_cast<uint64>(flags) & ~static_cast<uint64>(kAllFileTypeFlags)) != 0 ||
	    keep_head < 0 ||
	    keep_head > kMaxKeepHead)
	{
		return CR_MAKE_ERROR("The workspace state holds a file type it can't read");
	}

	FileType type;
	type.Base = static_cast<EFileTypeBase>(base);
	type.Flags = static_cast<EFileTypeFlags>(flags);
	type.KeepHead = static_cast<uint32>(keep_head);

	return type;
}

Result<> ReadHaveRow(const Statement& statement, HaveRow& out_row)
{
	out_row.FoldedPath = statement.GetText(0);
	out_row.Path = statement.GetText(1);
	out_row.Change = statement.GetId<ChangeId>(2);
	const ConstByteView content_id = statement.GetBlob(3);

	if (content_id.Size() != ContentHash::kSize)
	{
		return CR_MAKE_ERROR("The workspace state holds a bad content id for {}", out_row.Path);
	}

	Memory::Copy(static_cast<void*>(out_row.ContentId.Bytes), static_cast<const void*>(content_id.Data()), ContentHash::kSize);
	out_row.Size = statement.GetUInt64(4);
	out_row.WriteTime = statement.GetInt64(5);
	CR_TRY_ASSIGN(out_row.Type, ReadType(statement, 6));
	out_row.StoredSize = statement.GetUInt64(9);
	out_row.bOffBase = statement.GetInt64(10) != 0;

	return {};
}

Result<> ReadOpenedRow(const Statement& statement, OpenedRow& out_row)
{
	out_row.FoldedPath = statement.GetText(0);
	out_row.Path = statement.GetText(1);
	const int64 action = statement.GetInt64(2);

	if (action < 0 || action > static_cast<int64>(EFileAction::Integrate))
	{
		return CR_MAKE_ERROR("The workspace state holds a bad action for {}", out_row.Path);
	}

	out_row.Action = static_cast<EFileAction>(action);
	out_row.BaseChange = statement.GetId<ChangeId>(3);
	CR_TRY_ASSIGN(out_row.Type, ReadType(statement, 4));
	out_row.PendingChange = statement.GetId<PendingChangeId>(7);
	out_row.MoveSource = statement.GetText(8);
	out_row.MoveTarget = statement.GetText(9);
	out_row.bNeedsResolve = statement.GetInt64(10) != 0;
	out_row.bLocked = statement.GetInt64(11) != 0;
	out_row.HeadChange = statement.GetId<ChangeId>(12);

	return {};
}

Result<> BindType(Statement& statement, int32 first_index, const FileType& type)
{
	CR_TRY(statement.BindInt64(first_index, static_cast<int64>(type.Base)));
	CR_TRY(statement.BindInt64(first_index + 1, static_cast<int64>(type.Flags)));

	return statement.BindInt64(first_index + 2, static_cast<int64>(type.KeepHead));
}

Result<> CheckPath(StringView path)
{
	Result<> valid = ValidateStreamPath(path);

	if (!valid)
	{
		return CR_MAKE_ERROR("The have list can't hold '{}': {}", path, valid.error().Message());
	}

	return {};
}

Result<> RunRemoves(Database& database, StringView table, Span<const String> paths)
{
	if (paths.IsEmpty())
	{
		return {};
	}

	CR_TRY_ASSIGN(Statement statement, database.Prepare(Format("DELETE FROM {} WHERE FoldedPath = ?1", table).View()));

	for (const String& path : paths)
	{
		statement.Reset();
		CR_TRY(statement.BindText(1, FoldPathCase(path.View()).View()));
		CR_TRY(statement.Run());
	}

	return {};
}

Array<size_t> SortByFoldedPath(Span<const String> folded_paths)
{
	Array<size_t> order;
	order.Resize(folded_paths.Size());

	for (size_t index = 0; index < order.Size(); ++index)
	{
		order[index] = index;
	}

	std::sort(order.Data(), order.Data() + order.Size(), [&](size_t left, size_t right) {
		return folded_paths[left].View() < folded_paths[right].View();
	});

	return order;
}

Result<> RunHaveUpserts(Database& database, Span<const HaveRow> rows)
{
	if (rows.IsEmpty())
	{
		return {};
	}

	CR_TRY_ASSIGN(
		Statement statement,
		database.Prepare(
			Format("INSERT OR REPLACE INTO Have ({}) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)", kHaveColumns)
				.View()));
	Array<String> folded_paths;
	folded_paths.Reserve(rows.Size());

	for (const HaveRow& row : rows)
	{
		CR_TRY(CheckPath(row.Path.View()));
		folded_paths.PushBack(FoldPathCase(row.Path.View()));
	}

	const Array<size_t> order = SortByFoldedPath(Span<const String>(folded_paths.Data(), folded_paths.Size()));

	for (const size_t index : order)
	{
		const HaveRow& row = rows[index];
		const uint64 stored_size = row.StoredSize == 0 && row.Size != 0 ? row.Size : row.StoredSize;
		statement.Reset();
		CR_TRY(statement.BindText(1, folded_paths[index].View()));
		CR_TRY(statement.BindText(2, row.Path.View()));
		CR_TRY(statement.BindId(3, row.Change));
		CR_TRY(statement.BindBlob(4, ConstByteView(reinterpret_cast<const std::byte*>(row.ContentId.Bytes), ContentHash::kSize)));
		CR_TRY(statement.BindUInt64(5, row.Size));
		CR_TRY(statement.BindInt64(6, row.WriteTime));
		CR_TRY(BindType(statement, 7, row.Type));
		CR_TRY(statement.BindUInt64(10, stored_size));
		CR_TRY(statement.BindInt64(11, row.bOffBase ? 1 : 0));
		CR_TRY(statement.Run());
	}

	return {};
}

Result<> RunOpenedUpserts(Database& database, Span<const OpenedRow> rows)
{
	if (rows.IsEmpty())
	{
		return {};
	}

	CR_TRY_ASSIGN(
		Statement statement,
		database.Prepare(
			Format(
				"INSERT OR REPLACE INTO Opened ({}) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13)",
				kOpenedColumns)
				.View()));

	for (const OpenedRow& row : rows)
	{
		CR_TRY(CheckPath(row.Path.View()));
		statement.Reset();
		CR_TRY(statement.BindText(1, FoldPathCase(row.Path.View()).View()));
		CR_TRY(statement.BindText(2, row.Path.View()));
		CR_TRY(statement.BindInt64(3, static_cast<int64>(row.Action)));
		CR_TRY(statement.BindId(4, row.BaseChange));
		CR_TRY(BindType(statement, 5, row.Type));
		CR_TRY(statement.BindId(8, row.PendingChange));
		CR_TRY(statement.BindText(9, row.MoveSource.View()));
		CR_TRY(statement.BindText(10, row.MoveTarget.View()));
		CR_TRY(statement.BindInt64(11, row.bNeedsResolve ? 1 : 0));
		CR_TRY(statement.BindInt64(12, row.bLocked ? 1 : 0));
		CR_TRY(statement.BindId(13, row.HeadChange));
		CR_TRY(statement.Run());
	}

	return {};
}

Result<> RunTextSets(Database& database, Span<const StateText> texts)
{
	if (texts.IsEmpty())
	{
		return {};
	}

	CR_TRY_ASSIGN(Statement statement, database.Prepare("INSERT OR REPLACE INTO Text (Key, Value) VALUES (?1, ?2)"));

	for (const StateText& text : texts)
	{
		statement.Reset();
		CR_TRY(statement.BindText(1, text.Key.View()));
		CR_TRY(statement.BindText(2, text.Value.View()));
		CR_TRY(statement.Run());
	}

	return {};
}

Result<> RunTextClears(Database& database, Span<const String> keys)
{
	if (keys.IsEmpty())
	{
		return {};
	}

	CR_TRY_ASSIGN(Statement statement, database.Prepare("DELETE FROM Text WHERE Key = ?1"));

	for (const String& key : keys)
	{
		statement.Reset();
		CR_TRY(statement.BindText(1, key.View()));
		CR_TRY(statement.Run());
	}

	return {};
}

Result<> RunSetBaseChange(Database& database, ChangeId change)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare("UPDATE Meta SET Value = ?1 WHERE Key = 'BaseChange'"));
	CR_TRY(statement.BindId(1, change));

	return statement.Run();
}

} // namespace

OpenedRow ToOpenedRow(const OpenedRecord& record)
{
	OpenedRow row;
	row.Path = record.StreamPath;
	row.FoldedPath = FoldPathCase(record.StreamPath.View());
	row.Action = record.Action;
	row.BaseChange = record.BaseChange;
	row.Type = record.Type;
	row.PendingChange = record.Change;
	row.MoveSource = record.MoveSource;
	row.MoveTarget = record.MoveTarget;
	row.bNeedsResolve = record.bNeedsResolve;
	row.bLocked = record.bLocked;
	row.HeadChange = record.HeadChange;

	return row;
}

HaveList& HaveList::operator=(HaveList&& other) noexcept
{
	if (this != &other)
	{
		mFindStatement = Statement();
		mFindOpenedStatement = Statement();
		mDatabase = std::move(other.mDatabase);
		mFindStatement = std::move(other.mFindStatement);
		mFindOpenedStatement = std::move(other.mFindOpenedStatement);
	}

	return *this;
}

Result<HaveList> HaveList::Open(StringView path, bool create)
{
	HaveList list;
	CR_TRY_ASSIGN(list.mDatabase, Database::Open(path, create ? EDatabaseOpenFlags::Create : EDatabaseOpenFlags::None));
	CR_TRY(MigrateDatabase(list.mDatabase, Span<const StringView>(kSchemaSteps, std::size(kSchemaSteps))));

	return list;
}

Result<ChangeId> HaveList::GetBaseChange()
{
	CR_TRY_ASSIGN(Statement statement, mDatabase.Prepare("SELECT Value FROM Meta WHERE Key = 'BaseChange'"));
	CR_TRY_ASSIGN(const bool has_row, statement.Step());

	if (!has_row)
	{
		return ChangeId{};
	}

	return statement.GetId<ChangeId>(0);
}

Result<> HaveList::SetBaseChange(ChangeId change)
{
	return RunSetBaseChange(mDatabase, change);
}

Result<> HaveList::Apply(const HaveListBatch& batch)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(mDatabase));
	CR_TRY(RunRemoves(mDatabase, "Have", Span<const String>(batch.Removes.Data(), batch.Removes.Size())));
	CR_TRY(RunHaveUpserts(mDatabase, Span<const HaveRow>(batch.Upserts.Data(), batch.Upserts.Size())));

	if (batch.BaseChange.HasValue())
	{
		CR_TRY(RunSetBaseChange(mDatabase, *batch.BaseChange));
	}

	if (batch.bClearOffBase)
	{
		CR_TRY(mDatabase.Execute("UPDATE Have SET OffBase = 0 WHERE OffBase != 0"));
	}

	if (batch.bReplaceOpened)
	{
		CR_TRY(mDatabase.Execute("DELETE FROM Opened"));
	}

	CR_TRY(RunRemoves(mDatabase, "Opened", Span<const String>(batch.OpenedRemoves.Data(), batch.OpenedRemoves.Size())));
	CR_TRY(RunOpenedUpserts(
		mDatabase,
		Span<const OpenedRow>(batch.OpenedUpserts.Data(), batch.OpenedUpserts.Size())));
	CR_TRY(RunTextClears(mDatabase, Span<const String>(batch.TextClears.Data(), batch.TextClears.Size())));
	CR_TRY(RunTextSets(mDatabase, Span<const StateText>(batch.TextSets.Data(), batch.TextSets.Size())));

	return transaction.Commit();
}

Result<> HaveList::Upsert(Span<const HaveRow> rows)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(mDatabase));
	CR_TRY(RunHaveUpserts(mDatabase, rows));

	return transaction.Commit();
}

Result<> HaveList::Remove(Span<const String> paths)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(mDatabase));
	CR_TRY(RunRemoves(mDatabase, "Have", paths));

	return transaction.Commit();
}

Result<Optional<HaveRow>> HaveList::Find(StringView path)
{
	if (!mFindStatement.IsValid())
	{
		CR_TRY_ASSIGN(
			mFindStatement,
			mDatabase.Prepare(Format("SELECT {} FROM Have WHERE FoldedPath = ?1", kHaveColumns).View()));
	}

	mFindStatement.Reset();
	CR_TRY(mFindStatement.BindText(1, FoldPathCase(path).View()));
	CR_TRY_ASSIGN(const bool has_row, mFindStatement.Step());

	if (!has_row)
	{
		mFindStatement.Reset();

		return Optional<HaveRow>();
	}

	HaveRow row;
	Result<> read = ReadHaveRow(mFindStatement, row);
	mFindStatement.Reset();
	CR_TRY(read);

	return Optional<HaveRow>(std::move(row));
}

Result<> HaveList::ForEach(HaveVisitor visit, StringView folder)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::BeginRead(mDatabase));
	const String trimmed_folder = FoldPathCase(TrimSlashes(folder));
	const bool has_folder = !trimmed_folder.IsEmpty();
	CR_TRY_ASSIGN(
		Statement statement,
		mDatabase.Prepare(Format(
							  "SELECT {} FROM Have{} ORDER BY FoldedPath",
							  kHaveColumns,
							  has_folder ? " WHERE FoldedPath >= ?1 AND FoldedPath < ?2" : "")
		                      .View()));

	if (has_folder)
	{
		CR_TRY(statement.BindText(1, Format("{}/", trimmed_folder).View()));
		CR_TRY(statement.BindText(2, Format("{}0", trimmed_folder).View()));
	}

	HaveRow row;

	for (;;)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		CR_TRY(ReadHaveRow(statement, row));
		CR_TRY(visit(row));
	}

	statement = Statement();

	return transaction.Commit();
}

Result<> HaveList::ForEachOffBaseOrAfter(ChangeId base, HaveVisitor visit)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::BeginRead(mDatabase));
	CR_TRY_ASSIGN(
		Statement statement,
		mDatabase.Prepare(Format(
							  "SELECT {} FROM Have WHERE OffBase != 0 OR Change > ?1 ORDER BY FoldedPath",
							  kHaveColumns)
		                      .View()));
	CR_TRY(statement.BindId(1, base));

	HaveRow row;

	for (;;)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		CR_TRY(ReadHaveRow(statement, row));
		CR_TRY(visit(row));
	}

	statement = Statement();

	return transaction.Commit();
}

Result<bool> HaveList::HasFiles(StringView path)
{
	const String folded = FoldPathCase(TrimSlashes(path));
	CR_TRY_ASSIGN(
		Statement statement,
		mDatabase.Prepare("SELECT EXISTS(SELECT 1 FROM Have WHERE FoldedPath = ?1) "
		                  "OR EXISTS(SELECT 1 FROM Have WHERE FoldedPath >= ?2 AND FoldedPath < ?3) "
		                  "OR EXISTS(SELECT 1 FROM Opened WHERE FoldedPath = ?1) "
		                  "OR EXISTS(SELECT 1 FROM Opened WHERE FoldedPath >= ?2 AND FoldedPath < ?3)"));
	CR_TRY(statement.BindText(1, folded.View()));
	CR_TRY(statement.BindText(2, Format("{}/", folded).View()));
	CR_TRY(statement.BindText(3, Format("{}0", folded).View()));
	CR_TRY_ASSIGN(const bool has_row, statement.Step());

	return has_row && statement.GetUInt64(0) != 0;
}

Result<uint64> HaveList::Count()
{
	CR_TRY_ASSIGN(Statement statement, mDatabase.Prepare("SELECT COUNT(*) FROM Have"));
	CR_TRY_ASSIGN(const bool has_row, statement.Step());

	return has_row ? statement.GetUInt64(0) : 0;
}

Result<> HaveList::ReplaceOpened(Span<const OpenedRow> rows)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(mDatabase));
	CR_TRY(mDatabase.Execute("DELETE FROM Opened"));
	CR_TRY(RunOpenedUpserts(mDatabase, rows));

	return transaction.Commit();
}

Result<> HaveList::UpdateOpened(Span<const OpenedRow> upserts, Span<const String> removes)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(mDatabase));
	CR_TRY(RunRemoves(mDatabase, "Opened", removes));
	CR_TRY(RunOpenedUpserts(mDatabase, upserts));

	return transaction.Commit();
}

Result<Optional<OpenedRow>> HaveList::FindOpened(StringView path)
{
	if (!mFindOpenedStatement.IsValid())
	{
		CR_TRY_ASSIGN(
			mFindOpenedStatement,
			mDatabase.Prepare(Format("SELECT {} FROM Opened WHERE FoldedPath = ?1", kOpenedColumns).View()));
	}

	mFindOpenedStatement.Reset();
	CR_TRY(mFindOpenedStatement.BindText(1, FoldPathCase(path).View()));
	CR_TRY_ASSIGN(const bool has_row, mFindOpenedStatement.Step());

	if (!has_row)
	{
		mFindOpenedStatement.Reset();

		return Optional<OpenedRow>();
	}

	OpenedRow row;
	Result<> read = ReadOpenedRow(mFindOpenedStatement, row);
	mFindOpenedStatement.Reset();
	CR_TRY(read);

	return Optional<OpenedRow>(std::move(row));
}

Result<Array<OpenedRow>> HaveList::GetOpened()
{
	CR_TRY_ASSIGN(
		Statement statement,
		mDatabase.Prepare(Format("SELECT {} FROM Opened ORDER BY FoldedPath", kOpenedColumns).View()));
	Array<OpenedRow> rows;

	for (;;)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		CR_TRY(ReadOpenedRow(statement, rows.EmplaceBack()));
	}

	return rows;
}

Result<Optional<String>> HaveList::GetText(StringView key)
{
	CR_TRY_ASSIGN(Statement statement, mDatabase.Prepare("SELECT Value FROM Text WHERE Key = ?1"));
	CR_TRY(statement.BindText(1, key));
	CR_TRY_ASSIGN(const bool has_row, statement.Step());

	if (!has_row)
	{
		return Optional<String>();
	}

	return Optional<String>(String(statement.GetText(0)));
}

Result<> HaveList::SetText(StringView key, StringView value)
{
	CR_TRY_ASSIGN(Statement statement, mDatabase.Prepare("INSERT OR REPLACE INTO Text (Key, Value) VALUES (?1, ?2)"));
	CR_TRY(statement.BindText(1, key));
	CR_TRY(statement.BindText(2, value));

	return statement.Run();
}

Result<> HaveList::ClearText(StringView key)
{
	CR_TRY_ASSIGN(Statement statement, mDatabase.Prepare("DELETE FROM Text WHERE Key = ?1"));
	CR_TRY(statement.BindText(1, key));

	return statement.Run();
}

} // namespace CR

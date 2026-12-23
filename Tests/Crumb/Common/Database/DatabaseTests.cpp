// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/Statement.hpp>
#include <Shared/TempPath.hpp>

#include <cstddef>
#include <limits>

using namespace CR;

namespace {

enum class TestId : uint64;


Database CreateTestDatabase(const TempPath& folder)
{
	Result<Database> database = Database::Open(folder.Sub("Test.db").View(), EDatabaseOpenFlags::Create);
	REQUIRE(database.has_value());
	const Result<> created = database->Execute(
		"CREATE TABLE Items (Id INTEGER PRIMARY KEY, Number INTEGER, Unsigned INTEGER, Ratio REAL, Name TEXT, "
		"Bytes BLOB, Owner INTEGER, Absent INTEGER)");
	REQUIRE(created.has_value());

	return std::move(*database);
}

} // namespace

TEST_CASE("Database: a new database is in WAL mode with foreign keys on")
{
	TempPath folder("DatabaseOpen", true);
	Database database = CreateTestDatabase(folder);

	Result<Statement> journal = database.Prepare("PRAGMA journal_mode");
	REQUIRE(journal.has_value());
	REQUIRE(*journal->Step());
	CHECK(journal->GetText(0) == StringView("wal"));

	Result<Statement> foreign_keys = database.Prepare("PRAGMA foreign_keys");
	REQUIRE(foreign_keys.has_value());
	REQUIRE(*foreign_keys->Step());
	CHECK(foreign_keys->GetInt64(0) == 1);

	Result<Statement> synchronous = database.Prepare("PRAGMA synchronous");
	REQUIRE(synchronous.has_value());
	REQUIRE(*synchronous->Step());
	CHECK(synchronous->GetInt64(0) == 1);
}

TEST_CASE("Database: opening a missing file fails without Create, and a read-only open can't write")
{
	TempPath folder("DatabaseFlags", true);

	CHECK_FALSE(Database::Open(folder.Sub("Missing.db").View()).has_value());
	CHECK_FALSE(FileExists(folder.Sub("Missing.db").View()));
	const EDatabaseOpenFlags both = EDatabaseOpenFlags::ReadOnly | EDatabaseOpenFlags::Create;
	CHECK_FALSE(Database::Open(folder.Sub("Both.db").View(), both).has_value());

	{
		Database writer = CreateTestDatabase(folder);
		REQUIRE(writer.Execute("INSERT INTO Items (Number) VALUES (1)").has_value());
	}

	Result<Database> reader = Database::Open(folder.Sub("Test.db").View(), EDatabaseOpenFlags::ReadOnly);
	REQUIRE(reader.has_value());
	CHECK(reader->IsReadOnly());
	CHECK_FALSE(reader->Execute("INSERT INTO Items (Number) VALUES (2)").has_value());

	Result<Statement> count = reader->Prepare("SELECT COUNT(*) FROM Items");
	REQUIRE(count.has_value());
	REQUIRE(*count->Step());
	CHECK(count->GetInt64(0) == 1);
}

TEST_CASE("Database: every bind type round-trips, including blobs with zero bytes and ids above 2^63")
{
	TempPath folder("DatabaseBinds", true);
	Database database = CreateTestDatabase(folder);

	const std::byte bytes[] = {std::byte{0}, std::byte{1}, std::byte{0}, std::byte{0xFF}, std::byte{0}};
	const uint64 big = (uint64(1) << 63) + 12345;
	const TestId id = static_cast<TestId>(std::numeric_limits<uint64>::max());

	Result<Statement> insert = database.Prepare(
		"INSERT INTO Items (Number, Unsigned, Ratio, Name, Bytes, Owner, Absent) VALUES (?, ?, ?, ?, ?, ?, ?)");
	REQUIRE(insert.has_value());
	REQUIRE(insert->BindInt64(1, std::numeric_limits<int64>::min()).has_value());
	REQUIRE(insert->BindUInt64(2, big).has_value());
	REQUIRE(insert->BindDouble(3, 0.25).has_value());
	REQUIRE(insert->BindText(4, StringView("na\0me", 5)).has_value());
	REQUIRE(insert->BindBlob(5, ConstByteView(bytes)).has_value());
	REQUIRE(insert->BindId(6, id).has_value());
	REQUIRE(insert->BindNull(7).has_value());
	REQUIRE(insert->Run().has_value());
	CHECK(database.GetNumChanges() == 1);
	const int64 row = database.GetLastInsertRowId();

	insert->Reset();
	REQUIRE(insert->BindAll(int32(-7), uint64(7), 1.5, StringView(""), ConstByteView(), TestId{3}, nullptr)
	            .has_value());
	REQUIRE(insert->Run().has_value());
	CHECK(database.GetLastInsertRowId() == row + 1);

	Result<Statement> select =
		database.Prepare("SELECT Number, Unsigned, Ratio, Name, Bytes, Owner, Absent FROM Items WHERE Id = ?");
	REQUIRE(select.has_value());
	REQUIRE(select->BindAll(row).has_value());
	REQUIRE(*select->Step());
	CHECK(select->GetColumnCount() == 7);
	CHECK(select->GetInt64(0) == std::numeric_limits<int64>::min());
	CHECK(select->GetUInt64(1) == big);
	CHECK(select->GetDouble(2) == 0.25);
	CHECK(select->GetText(3) == StringView("na\0me", 5));

	const ConstByteView blob = select->GetBlob(4);
	REQUIRE(blob.Size() == 5);

	for (size_t index = 0; index < blob.Size(); ++index)
	{
		CHECK(blob[index] == bytes[index]);
	}

	CHECK(select->GetId<TestId>(5) == id);
	CHECK(select->IsColumnNull(6));
	CHECK_FALSE(select->IsColumnNull(4));
	CHECK_FALSE(*select->Step());

	select->Reset();
	REQUIRE(select->BindAll(row + 1).has_value());
	REQUIRE(*select->Step());
	CHECK(select->GetInt64(0) == -7);
	CHECK(select->GetUInt64(1) == 7);
	CHECK(select->GetText(3).IsEmpty());
	CHECK_FALSE(select->IsColumnNull(3));
	CHECK(select->GetBlob(4).IsEmpty());
	CHECK_FALSE(select->IsColumnNull(4));
	CHECK(select->GetId<TestId>(5) == TestId{3});

	Result<Statement> by_id = database.Prepare("SELECT Number FROM Items WHERE Owner = ?");
	REQUIRE(by_id.has_value());
	REQUIRE(by_id->BindAll(id).has_value());
	REQUIRE(*by_id->Step());
	CHECK(by_id->GetInt64(0) == std::numeric_limits<int64>::min());
}

TEST_CASE("Database: errors carry SQLite's message and the SQL")
{
	TempPath folder("DatabaseErrors", true);
	Database database = CreateTestDatabase(folder);

	const Result<> executed = database.Execute("INSERT INTO Nowhere VALUES (1)");
	REQUIRE_FALSE(executed.has_value());
	CHECK(executed.error().Message().Contains(StringView("no such table")));
	CHECK(executed.error().Message().Contains(StringView("INSERT INTO Nowhere VALUES (1)")));

	const Result<Statement> prepared = database.Prepare("SELEC Name FROM Items");
	REQUIRE_FALSE(prepared.has_value());
	CHECK(prepared.error().Message().Contains(StringView("SELEC Name FROM Items")));

	const Result<Statement> two = database.Prepare("SELECT 1; SELECT 2");
	REQUIRE_FALSE(two.has_value());
	CHECK(two.error().Message().Contains(StringView("SELECT 1; SELECT 2")));
	CHECK(database.Prepare("SELECT 1; -- only a comment after it").has_value());

	REQUIRE(database.Execute("CREATE TABLE Unique1 (Name TEXT UNIQUE)").has_value());
	REQUIRE(database.Execute("INSERT INTO Unique1 VALUES ('a')").has_value());
	Result<Statement> insert = database.Prepare("INSERT INTO Unique1 VALUES (?)");
	REQUIRE(insert.has_value());
	REQUIRE(insert->BindAll(StringView("a")).has_value());

	const Result<bool> stepped = insert->Step();
	REQUIRE_FALSE(stepped.has_value());
	CHECK(stepped.error().Message().Contains(StringView("UNIQUE")));
	CHECK(stepped.error().Message().Contains(StringView("INSERT INTO Unique1 VALUES (?)")));

	const Result<> bound = insert->BindInt64(9, 1);
	REQUIRE_FALSE(bound.has_value());
	CHECK(bound.error().Message().Contains(StringView("INSERT INTO Unique1 VALUES (?)")));
}

TEST_CASE("Database: a foreign key violation is refused")
{
	TempPath folder("DatabaseForeignKeys", true);
	Database database = CreateTestDatabase(folder);
	REQUIRE(database.Execute("CREATE TABLE Child (Parent INTEGER NOT NULL REFERENCES Items(Id))").has_value());

	CHECK_FALSE(database.Execute("INSERT INTO Child VALUES (42)").has_value());
}

TEST_CASE("Database: BackupTo writes a database that opens and has the rows")
{
	TempPath folder("DatabaseBackup", true);
	Database database = CreateTestDatabase(folder);

	for (int64 index = 0; index < 100; ++index)
	{
		Result<Statement> insert = database.Prepare("INSERT INTO Items (Number, Name) VALUES (?, ?)");
		REQUIRE(insert.has_value());
		REQUIRE(insert->BindAll(index, StringView("row")).has_value());
		REQUIRE(insert->Run().has_value());
	}

	const String backup_path = folder.Sub("Backup.db");
	REQUIRE(database.BackupTo(backup_path.View()).has_value());
	REQUIRE(database.Execute("INSERT INTO Items (Number) VALUES (1000)").has_value());

	Result<Database> backup = Database::Open(backup_path.View());
	REQUIRE(backup.has_value());

	Result<Statement> count = backup->Prepare("SELECT COUNT(*), SUM(Number) FROM Items");
	REQUIRE(count.has_value());
	REQUIRE(*count->Step());
	CHECK(count->GetInt64(0) == 100);
	CHECK(count->GetInt64(1) == 4950);

	CHECK_FALSE(database.BackupTo(folder.Sub("missing/Backup.db").View()).has_value());
}

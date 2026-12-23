// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Shared/TempPath.hpp>

using namespace CR;

namespace {

Database CreateEmptyDatabase(const TempPath& folder)
{
	Result<Database> database = Database::Open(folder.Sub("Test.db").View(), EDatabaseOpenFlags::Create);
	REQUIRE(database.has_value());

	return std::move(*database);
}

int64 QueryNumber(Database& database, StringView sql)
{
	Result<Statement> statement = database.Prepare(sql);
	REQUIRE(statement.has_value());
	REQUIRE(*statement->Step());

	return statement->GetInt64(0);
}

bool HasTable(Database& database, StringView name)
{
	Result<Statement> statement = database.Prepare("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = ?");
	REQUIRE(statement.has_value());
	REQUIRE(statement->BindAll(name).has_value());
	REQUIRE(*statement->Step());

	return statement->GetInt64(0) == 1;
}

} // namespace

TEST_CASE("Transaction: a scope left without Commit rolls back, and Commit keeps the rows")
{
	TempPath folder("TransactionScope", true);
	Database database = CreateEmptyDatabase(folder);
	REQUIRE(database.Execute("CREATE TABLE Items (Number INTEGER)").has_value());

	{
		Result<Transaction> transaction = Transaction::Begin(database);
		REQUIRE(transaction.has_value());
		CHECK(transaction->IsActive());
		REQUIRE(database.Execute("INSERT INTO Items VALUES (1)").has_value());
		CHECK(QueryNumber(database, "SELECT COUNT(*) FROM Items") == 1);
	}

	CHECK(QueryNumber(database, "SELECT COUNT(*) FROM Items") == 0);

	{
		Result<Transaction> transaction = Transaction::Begin(database);
		REQUIRE(transaction.has_value());
		REQUIRE(database.Execute("INSERT INTO Items VALUES (2)").has_value());
		REQUIRE(transaction->Commit().has_value());
		CHECK_FALSE(transaction->IsActive());
		CHECK_FALSE(transaction->Commit().has_value());
	}

	CHECK(QueryNumber(database, "SELECT COUNT(*) FROM Items") == 1);

	{
		Result<Transaction> transaction = Transaction::Begin(database);
		REQUIRE(transaction.has_value());
		Transaction moved = std::move(*transaction);
		REQUIRE(database.Execute("INSERT INTO Items VALUES (3)").has_value());
		CHECK_FALSE(transaction->IsActive());
		CHECK(moved.IsActive());
	}

	CHECK(QueryNumber(database, "SELECT COUNT(*) FROM Items") == 1);
}

TEST_CASE("Transaction: a second write transaction on another connection waits out the busy timeout and fails")
{
	TempPath folder("TransactionBusy", true);
	Database database = CreateEmptyDatabase(folder);
	REQUIRE(database.Execute("CREATE TABLE Items (Number INTEGER); PRAGMA busy_timeout=50;").has_value());

	Result<Database> other = Database::Open(folder.Sub("Test.db").View());
	REQUIRE(other.has_value());
	REQUIRE(other->Execute("PRAGMA busy_timeout=50").has_value());

	Result<Transaction> first = Transaction::Begin(database);
	REQUIRE(first.has_value());

	const Result<Transaction> second = Transaction::Begin(*other);
	REQUIRE_FALSE(second.has_value());
	CHECK(second.error().Message().Contains(StringView("BEGIN IMMEDIATE")));
}

TEST_CASE("DatabaseSchema: migrations run once, resume from a middle version, and refuse a newer database")
{
	TempPath folder("Migrations", true);
	Database database = CreateEmptyDatabase(folder);

	const StringView steps[] = {
		"CREATE TABLE First (Number INTEGER)",
		"CREATE TABLE Second (Number INTEGER); INSERT INTO First VALUES (1)",
		"CREATE TABLE Third (Number INTEGER)",
		"INSERT INTO First VALUES (2)",
	};
	const Span<const StringView> all(steps);

	CHECK(*GetSchemaVersion(database) == 0);
	CHECK(*MigrateDatabase(database, all.First(2)) == 0);
	CHECK(*GetSchemaVersion(database) == 2);
	CHECK(HasTable(database, "Second"));
	CHECK_FALSE(HasTable(database, "Third"));

	CHECK(*MigrateDatabase(database, all.First(2)) == 2);
	CHECK(QueryNumber(database, "SELECT COUNT(*) FROM First") == 1);

	CHECK(*MigrateDatabase(database, all) == 2);
	CHECK(*GetSchemaVersion(database) == 4);
	CHECK(HasTable(database, "Third"));
	CHECK(QueryNumber(database, "SELECT COUNT(*) FROM First") == 2);

	CHECK(*MigrateDatabase(database, all) == 4);
	CHECK(QueryNumber(database, "SELECT COUNT(*) FROM First") == 2);

	CHECK_FALSE(MigrateDatabase(database, all.First(3)).has_value());
	CHECK(*GetSchemaVersion(database) == 4);
}

TEST_CASE("DatabaseSchema: a failing step leaves the schema and its version as they were")
{
	TempPath folder("MigrationFailure", true);
	Database database = CreateEmptyDatabase(folder);

	const StringView steps[] = {
		"CREATE TABLE First (Number INTEGER)",
		"CREATE TABLE Second (Number INTEGER)",
		"INSERT INTO Missing VALUES (1)",
	};
	const Span<const StringView> all(steps);

	REQUIRE(MigrateDatabase(database, all.First(1)).has_value());

	const Result<uint32> failed = MigrateDatabase(database, all);
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Message().Contains(StringView("INSERT INTO Missing VALUES (1)")));
	CHECK(*GetSchemaVersion(database) == 1);
	CHECK_FALSE(HasTable(database, "Second"));
}

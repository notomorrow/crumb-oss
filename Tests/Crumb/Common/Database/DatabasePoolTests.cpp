// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Database/DatabasePool.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Shared/TempPath.hpp>

#include <atomic>
#include <thread>
#include <vector>

using namespace CR;

namespace {

int64 CountItems(Database& database)
{
	Result<Statement> statement = database.Prepare("SELECT COUNT(*) FROM Items");
	REQUIRE(statement.has_value());
	REQUIRE(*statement->Step());

	return statement->GetInt64(0);
}

} // namespace

TEST_CASE("DatabasePool: a reader sees the last commit while a writer transaction is open")
{
	TempPath folder("PoolSnapshot", true);
	DatabasePool pool;
	REQUIRE(pool.Open(folder.Sub("Test.db").View(), 2, true).has_value());
	CHECK(pool.GetReaderCount() == 2);

	{
		DatabasePool::WriterAccess writer = pool.AcquireWriter();
		REQUIRE(writer->Execute("CREATE TABLE Items (Number INTEGER); INSERT INTO Items VALUES (1);").has_value());
	}

	DatabasePool::WriterAccess writer = pool.AcquireWriter();
	Result<Transaction> transaction = Transaction::Begin(writer.Get());
	REQUIRE(transaction.has_value());
	REQUIRE(writer->Execute("INSERT INTO Items VALUES (2); INSERT INTO Items VALUES (3);").has_value());

	DatabasePool::ReaderAccess reader = pool.AcquireReader();
	CHECK(reader->IsReadOnly());
	CHECK(CountItems(reader.Get()) == 1);
	CHECK(CountItems(writer.Get()) == 3);

	Result<Transaction> snapshot = Transaction::BeginRead(reader.Get());
	REQUIRE(snapshot.has_value());
	CHECK(CountItems(reader.Get()) == 1);

	REQUIRE(transaction->Commit().has_value());

	CHECK(CountItems(reader.Get()) == 1);
	REQUIRE(snapshot->Commit().has_value());
	CHECK(CountItems(reader.Get()) == 3);
}

TEST_CASE("DatabasePool: readers are handed out one per holder and come back when released")
{
	TempPath folder("PoolReaders", true);
	DatabasePool pool;
	REQUIRE(pool.Open(folder.Sub("Test.db").View(), 2, true).has_value());

	{
		DatabasePool::WriterAccess writer = pool.AcquireWriter();
		REQUIRE(writer->Execute("CREATE TABLE Items (Number INTEGER)").has_value());
	}

	{
		Optional<DatabasePool::ReaderAccess> first = pool.TryAcquireReader();
		Optional<DatabasePool::ReaderAccess> second = pool.TryAcquireReader();
		REQUIRE(first.HasValue());
		REQUIRE(second.HasValue());
		CHECK(&first->Get() != &second->Get());
		CHECK_FALSE(pool.TryAcquireReader().HasValue());
	}

	CHECK(pool.TryAcquireReader().HasValue());
}

TEST_CASE("DatabasePool: threads write and read at once without losing a row")
{
	TempPath folder("PoolThreads", true);
	DatabasePool pool;
	REQUIRE(pool.Open(folder.Sub("Test.db").View(), 3, true).has_value());

	{
		DatabasePool::WriterAccess writer = pool.AcquireWriter();
		REQUIRE(writer->Execute("CREATE TABLE Items (Number INTEGER)").has_value());
	}

	constexpr int32 kWriters = 4;
	constexpr int32 kRowsEach = 50;
	std::atomic<int32> failures = 0;
	std::atomic<bool> writing = true;
	std::vector<std::thread> threads;

	for (int32 thread = 0; thread < kWriters; ++thread)
	{
		threads.emplace_back([&] {
			for (int32 row = 0; row < kRowsEach; ++row)
			{
				DatabasePool::WriterAccess writer = pool.AcquireWriter();
				Result<Transaction> transaction = Transaction::Begin(writer.Get());

				if (!transaction.has_value())
				{
					failures.fetch_add(1);

					continue;
				}

				if (!writer->Execute("INSERT INTO Items VALUES (1)").has_value() || !transaction->Commit().has_value())
				{
					failures.fetch_add(1);
				}
			}
		});
	}

	std::vector<std::thread> readers;

	for (int32 thread = 0; thread < 6; ++thread)
	{
		readers.emplace_back([&] {
			int64 last = 0;

			while (writing.load())
			{
				DatabasePool::ReaderAccess reader = pool.AcquireReader();
				Result<Statement> statement = reader->Prepare("SELECT COUNT(*) FROM Items");

				if (!statement.has_value() || !statement->Step().value_or(false) || statement->GetInt64(0) < last)
				{
					failures.fetch_add(1);

					continue;
				}

				last = statement->GetInt64(0);
			}
		});
	}

	for (std::thread& thread : threads)
	{
		thread.join();
	}

	writing.store(false);

	for (std::thread& thread : readers)
	{
		thread.join();
	}

	CHECK(failures.load() == 0);

	DatabasePool::ReaderAccess reader = pool.AcquireReader();
	CHECK(CountItems(reader.Get()) == kWriters * kRowsEach);
}

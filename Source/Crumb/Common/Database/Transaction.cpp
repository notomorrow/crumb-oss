// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Database/Transaction.hpp>

#include <Crumb/Common/Database/Database.hpp>

#include <utility>

namespace CR {

Transaction::Transaction(Database& database) : mpDatabase(&database) {}

Transaction::Transaction(Transaction&& other) noexcept : mpDatabase(std::exchange(other.mpDatabase, nullptr)) {}

Transaction& Transaction::operator=(Transaction&& other) noexcept
{
	if (this != &other)
	{
		(void)Rollback();
		mpDatabase = std::exchange(other.mpDatabase, nullptr);
	}

	return *this;
}

Transaction::~Transaction()
{
	(void)Rollback();
}

Result<Transaction> Transaction::Begin(Database& database)
{
	CR_TRY(database.Execute("BEGIN IMMEDIATE"));

	return Transaction(database);
}

Result<Transaction> Transaction::BeginRead(Database& database)
{
	CR_TRY(database.Execute("BEGIN DEFERRED"));

	return Transaction(database);
}

Result<> Transaction::Commit()
{
	if (mpDatabase == nullptr)
	{
		return Error(String("The transaction has already ended"));
	}

	if (Result<> committed = mpDatabase->Execute("COMMIT"); !committed.has_value())
	{
		(void)Rollback();

		return committed;
	}

	mpDatabase = nullptr;

	return {};
}

Result<> Transaction::Rollback()
{
	if (mpDatabase == nullptr)
	{
		return {};
	}

	Database* database = std::exchange(mpDatabase, nullptr);

	return database->Execute("ROLLBACK");
}

} // namespace CR

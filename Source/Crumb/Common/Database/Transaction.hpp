// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Macros.hpp>
#include <Core/Result.hpp>

namespace CR {

class Database;

class Transaction
{
public:
	Transaction() = default;
	Transaction(Transaction&& other) noexcept;
	Transaction& operator=(Transaction&& other) noexcept;
	Transaction(const Transaction&) = delete;
	Transaction& operator=(const Transaction&) = delete;
	~Transaction();

	static Result<Transaction> Begin(Database& database);

	static Result<Transaction> BeginRead(Database& database);

	CR_FORCEINLINE bool IsActive() const
	{
		return mpDatabase != nullptr;
	}

	Result<> Commit();

	Result<> Rollback();

private:
	explicit Transaction(Database& database);

private:
	Database* mpDatabase = nullptr;
};

} // namespace CR

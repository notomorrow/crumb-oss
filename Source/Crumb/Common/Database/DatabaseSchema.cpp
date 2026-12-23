// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Database/DatabaseSchema.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/Transaction.hpp>

namespace CR {

Result<uint32> GetSchemaVersion(Database& database)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare("PRAGMA user_version"));
	CR_TRY_ASSIGN(const bool has_row, statement.Step());

	if (!has_row || statement.GetInt64(0) < 0)
	{
		return CR_MAKE_ERROR("The database {} has no usable user_version", database.GetPath());
	}

	return static_cast<uint32>(statement.GetInt64(0));
}

Result<uint32> MigrateDatabase(Database& database, Span<const StringView> steps)
{
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(database));
	CR_TRY_ASSIGN(const uint32 version, GetSchemaVersion(database));

	if (version > steps.Size())
	{
		return CR_MAKE_ERROR(
			"The database {} is at schema version {}, newer than the {} this program knows",
			database.GetPath(),
			version,
			steps.Size());
	}

	if (version == steps.Size())
	{
		return version;
	}

	for (size_t step = version; step < steps.Size(); ++step)
	{
		CR_TRY(database.Execute(steps[step]));
	}

	CR_TRY(database.Execute(Format("PRAGMA user_version={}", steps.Size()).View()));
	CR_TRY(transaction.Commit());

	return version;
}

} // namespace CR

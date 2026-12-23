// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Database/Transaction.hpp>

namespace CR {

DepotResult<PermissionsTable> Depot::GetPermissions()
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare("SELECT Subject, IsGroup, Level, Pattern FROM Permissions ORDER BY Position"));

	PermissionsTable table;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			return table;
		}

		const StringView subject = statement.GetText(0);
		const bool is_group = statement.GetInt64(1) != 0;
		const int64 level = statement.GetInt64(2);
		const StringView pattern = statement.GetText(3);

		if (level < static_cast<int64>(EPermissionLevel::None) || level > static_cast<int64>(EPermissionLevel::Admin))
		{
			return CR_MAKE_DEPOT_ERROR(
				Internal,
				"The stored permission row for {} has unknown level {}",
				subject,
				level);
		}

		Result<> added = table.AddRow(subject, is_group, static_cast<EPermissionLevel>(level), pattern);

		if (!added.has_value())
		{
			return CR_MAKE_DEPOT_ERROR(
				Internal,
				"The stored permission row for {} can't be read: {}",
				subject,
				added.error().Message());
		}
	}
}

DepotResult<> Depot::SetPermissions(const PermissionsTable& permissions)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(writer->Execute("DELETE FROM Permissions"));
	CR_TRY_ASSIGN(
		Statement insert,
		writer->Prepare("INSERT INTO Permissions (Position, Subject, IsGroup, Level, Pattern) "
		                "VALUES (?1, ?2, ?3, ?4, ?5)"));

	for (size_t index = 0; index < permissions.Rows().Size(); ++index)
	{
		const PermissionRow& row = permissions.Rows()[index];
		insert.Reset();
		CR_TRY(insert.BindAll(
			index + 1,
			row.Subject.View(),
			row.bIsGroup ? int64(1) : int64(0),
			static_cast<int64>(row.Level),
			row.Pattern.View()));
		CR_TRY(insert.Run());
	}

	insert = Statement();
	CR_TRY(transaction.Commit());

	return {};
}

} // namespace CR

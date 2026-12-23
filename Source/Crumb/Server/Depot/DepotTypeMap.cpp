// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Server/Depot/DepotOpener.hpp>

namespace CR {

using namespace DepotDetail;

DepotResult<TypeMap> Depot::GetTypeMap()
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();

	return ReadTypeMap(reader.Get());
}

DepotResult<> Depot::SetTypeMap(const TypeMap& type_map)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(writer->Execute("DELETE FROM TypeMap"));
	CR_TRY_ASSIGN(Statement insert, writer->Prepare("INSERT INTO TypeMap (Position, Pattern, Type) VALUES (?1, ?2, ?3)"));

	for (size_t index = 0; index < type_map.Rows().Size(); ++index)
	{
		const TypeMapRow& row = type_map.Rows()[index];
		insert.Reset();
		CR_TRY(insert.BindAll(index + 1, row.Pattern.View(), row.Type.ToString().View()));
		CR_TRY(insert.Run());
	}

	insert = Statement();
	CR_TRY(transaction.Commit());

	return {};
}

} // namespace CR

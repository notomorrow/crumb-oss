// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PancakeSpec.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

namespace {

constexpr StringView kStackSelect =
	"SELECT k.Id, k.Name, k.Stream, '//' || d.Name || '/' || s.Name, k.CreatedTime, t.Version, t.Change "
	"FROM Stacks k JOIN Streams s ON s.Id = k.Stream JOIN Depots d ON d.Id = s.Depot "
	"LEFT JOIN Pancakes t ON t.Stack = k.Id AND t.Number = "
	"(SELECT MAX(p.Number) FROM Pancakes p WHERE p.Stack = k.Id AND p.Withdrawn = 0) ";

constexpr StringView kPancakeSelect =
	"SELECT p.Number, p.Version, p.Change, p.User, u.Name, p.Time, p.Withdrawn, p.Notes "
	"FROM Pancakes p JOIN Users u ON u.Id = p.User ";

DepotStack ReadStackRow(const Statement& statement)
{
	DepotStack stack;
	stack.Id = statement.GetId<StackId>(0);
	stack.Name = statement.GetText(1);
	stack.Stream = statement.GetId<StreamId>(2);
	stack.StreamRoot = statement.GetText(3);
	stack.CreatedTime = statement.GetUInt64(4);

	if (!statement.IsColumnNull(5))
	{
		stack.TopVersion = statement.GetText(5);
		stack.TopChange = statement.GetId<ChangeId>(6);
	}

	return stack;
}

DepotPancake ReadPancakeRow(const Statement& statement)
{
	DepotPancake pancake;
	pancake.Number = static_cast<uint32>(statement.GetUInt64(0));
	pancake.Version = statement.GetText(1);
	pancake.Change = statement.GetId<ChangeId>(2);
	pancake.User = statement.GetId<UserId>(3);
	pancake.UserName = statement.GetText(4);
	pancake.Time = statement.GetUInt64(5);
	pancake.bWithdrawn = statement.GetInt64(6) != 0;
	pancake.Notes = statement.GetText(7);

	return pancake;
}

DepotResult<Optional<DepotStack>> ReadStackNamed(Database& database, StringView name)
{
	CR_TRY_ASSIGN(Statement statement, database.Prepare(Format("{}WHERE k.FoldedName = ?1", kStackSelect).View()));
	CR_TRY(statement.BindText(1, FoldPathCase(name).View()));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return Optional<DepotStack>();
	}

	return Optional<DepotStack>(ReadStackRow(statement));
}

DepotResult<Optional<DepotPancake>> ReadPancakeVersion(Database& database, StackId stack, StringView version)
{
	CR_TRY_ASSIGN(
		Statement statement,
		database.Prepare(Format("{}WHERE p.Stack = ?1 AND p.FoldedVersion = ?2", kPancakeSelect).View()));
	CR_TRY(statement.BindAll(stack, FoldPathCase(version).View()));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return Optional<DepotPancake>();
	}

	return Optional<DepotPancake>(ReadPancakeRow(statement));
}

DepotResult<> CheckTaggedChange(Database& database, StackId stack, ChangeId change)
{
	CR_TRY_ASSIGN(
		Statement statement,
		database.Prepare("SELECT (SELECT NextChange - 1 FROM Server WHERE Key = 1), "
		                 "EXISTS (SELECT 1 FROM Changes c JOIN Stacks k ON k.Stream = c.Stream WHERE k.Id = ?1 AND c.Id <= ?2)"));
	CR_TRY(statement.BindAll(stack, change));
	CR_TRY(statement.Step());
	const ChangeId latest = statement.GetId<ChangeId>(0);

	if (change == ChangeId(0) || change > latest)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no change {}, the newest being {}", change, latest);
	}

	if (statement.GetInt64(1) == 0)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "Nothing was submitted to the stack's stream by change {}", change);
	}

	return {};
}

} // namespace

DepotResult<DepotStack> Depot::CreateStack(UserId user, StringView name, StringView stream_root)
{
	if (Result<> valid = ValidateStackName(name); !valid)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "{}", valid.error().Message());
	}

	CR_TRY_ASSIGN(const DepotStream stream, FindStream(stream_root));

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const Optional<DepotStack> existing, ReadStackNamed(writer.Get(), name));

	if (existing.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(AlreadyExists, "A stack called {} exists", name);
	}

	DepotStack stack;
	stack.Name = name;
	stack.Stream = stream.Id;
	stack.StreamRoot = stream.Root;
	stack.CreatedTime = Depot::NowSeconds();

	CR_TRY_ASSIGN(
		Statement insert,
		writer->Prepare("INSERT INTO Stacks (Name, FoldedName, Stream, User, CreatedTime) VALUES (?1, ?2, ?3, ?4, ?5)"));
	CR_TRY(insert.BindAll(name, FoldPathCase(name).View(), stream.Id, user, stack.CreatedTime));
	CR_TRY(insert.Run());
	stack.Id = static_cast<StackId>(writer->GetLastInsertRowId());

	CR_TRY(transaction.Commit());

	return stack;
}

DepotResult<DepotStack> Depot::FindStack(StringView name)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Optional<DepotStack> stack, ReadStackNamed(reader.Get(), name));

	if (!stack.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no stack {}", name);
	}

	return std::move(*stack);
}

DepotResult<Array<DepotStack>> Depot::ListStacks()
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Statement statement, reader->Prepare(Format("{}ORDER BY k.FoldedName", kStackSelect).View()));
	Array<DepotStack> stacks;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		stacks.PushBack(ReadStackRow(statement));
	}

	return stacks;
}

DepotResult<DepotPublishedPancake> Depot::PublishPancake(
	UserId user,
	StackId stack,
	StringView version,
	ChangeId change,
	StringView notes)
{
	if (Result<> valid = ValidatePancakeVersion(version); !valid)
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "{}", valid.error().Message());
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(CheckTaggedChange(writer.Get(), stack, change));
	CR_TRY_ASSIGN(Optional<DepotPancake> existing, ReadPancakeVersion(writer.Get(), stack, version));
	DepotPublishedPancake published;

	if (existing.HasValue())
	{
		if (existing->Change != change)
		{
			return CR_MAKE_DEPOT_ERROR(
				AlreadyExists,
				"Version {} is already published, at change {}",
				existing->Version,
				existing->Change);
		}

		published.Pancake = std::move(*existing);

		if (!notes.IsEmpty() && published.Pancake.Notes.View() != notes)
		{
			CR_TRY_ASSIGN(
				Statement update,
				writer->Prepare("UPDATE Pancakes SET Notes = ?3 WHERE Stack = ?1 AND Number = ?2"));
			CR_TRY(update.BindAll(stack, published.Pancake.Number, notes));
			CR_TRY(update.Run());
			CR_TRY(transaction.Commit());
			published.Pancake.Notes = notes;
		}

		return published;
	}

	CR_TRY_ASSIGN(
		Statement insert,
		writer->Prepare("INSERT INTO Pancakes (Stack, Number, Version, FoldedVersion, Change, User, Time, Notes) "
		                "VALUES (?1, (SELECT COALESCE(MAX(Number), 0) + 1 FROM Pancakes WHERE Stack = ?1), "
		                "?2, ?3, ?4, ?5, ?6, ?7)"));
	CR_TRY(insert.BindAll(stack, version, FoldPathCase(version).View(), change, user, Depot::NowSeconds(), notes));
	CR_TRY(insert.Run());

	CR_TRY_ASSIGN(Optional<DepotPancake> inserted, ReadPancakeVersion(writer.Get(), stack, version));

	if (!inserted.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(Internal, "The published pancake {} can't be read back", version);
	}

	CR_TRY(transaction.Commit());
	published.Pancake = std::move(*inserted);
	published.bPublished = true;

	return published;
}

DepotResult<DepotPancake> Depot::GetPancake(StackId stack, StringView version)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Optional<DepotPancake> pancake, ReadPancakeVersion(reader.Get(), stack, version));

	if (!pancake.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "The stack has no pancake {}", version);
	}

	return std::move(*pancake);
}

DepotResult<DepotPancake> Depot::GetTopPancake(StackId stack)
{
	CR_TRY_ASSIGN(Array<DepotPancake> newest, ListPancakes(stack, 1));

	if (newest.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "The stack has no pancakes");
	}

	return std::move(newest[0]);
}

DepotResult<Array<DepotPancake>> Depot::ListPancakes(
	StackId stack,
	uint32 max_pancakes,
	Optional<uint32> before,
	bool include_withdrawn)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare(Format(
							"{}WHERE p.Stack = ?1 AND (?2 IS NULL OR p.Number < ?2) AND (?3 OR p.Withdrawn = 0) "
							"ORDER BY p.Number DESC LIMIT ?4",
							kPancakeSelect)
		                    .View()));
	CR_TRY(statement.BindId(1, stack));

	if (before.HasValue())
	{
		CR_TRY(statement.BindUInt64(2, *before));
	}

	CR_TRY(statement.BindInt64(3, include_withdrawn ? 1 : 0));
	CR_TRY(statement.BindInt64(4, max_pancakes == kAllRows ? -1 : static_cast<int64>(max_pancakes)));
	Array<DepotPancake> pancakes;

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		pancakes.PushBack(ReadPancakeRow(statement));
	}

	return pancakes;
}

DepotResult<DepotPancake> Depot::SetPancakeWithdrawn(StackId stack, StringView version, bool withdrawn)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(Optional<DepotPancake> pancake, ReadPancakeVersion(writer.Get(), stack, version));

	if (!pancake.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "The stack has no pancake {}", version);
	}

	if (pancake->bWithdrawn != withdrawn)
	{
		CR_TRY_ASSIGN(
			Statement update,
			writer->Prepare("UPDATE Pancakes SET Withdrawn = ?3 WHERE Stack = ?1 AND Number = ?2"));
		CR_TRY(update.BindAll(stack, pancake->Number, withdrawn));
		CR_TRY(update.Run());
		CR_TRY(transaction.Commit());
		pancake->bWithdrawn = withdrawn;
	}

	return std::move(*pancake);
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Time.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Depot/DepotSchema.hpp>
#include <Crumb/Server/Depot/SecureRandom.hpp>

namespace CR {

using namespace DepotDetail;

namespace {

DepotResult<ContentHash> HashTokenText(StringView token)
{
	const Optional<ContentHash> bytes = ContentHash::TryParse(token);

	if (!bytes.HasValue())
	{
		return CR_MAKE_DEPOT_ERROR(Unauthenticated, "The token is malformed");
	}

	return HashContent(HashBlob(*bytes));
}

DepotUser ReadUserRow(const Statement& statement)
{
	DepotUser record;
	record.Id = statement.GetId<UserId>(0);
	record.Name = statement.GetText(1);
	record.PasswordHash = statement.GetText(2);
	record.State = static_cast<EUserState>(statement.GetInt64(3));
	record.CreatedTime = statement.GetUInt64(4);

	return record;
}

DepotResult<UserId> InsertUser(Database& writer, StringView name, StringView password_hash)
{
	CR_TRY(ValidateName("user", name));
	const String folded = FoldPathCase(name);

	{
		CR_TRY_ASSIGN(Statement existing, writer.Prepare("SELECT 1 FROM Users WHERE FoldedName = ?1"));
		CR_TRY(existing.BindText(1, folded.View()));
		CR_TRY_ASSIGN(const bool found, existing.Step());

		if (found)
		{
			return CR_MAKE_DEPOT_ERROR(AlreadyExists, "A user called {} exists", name);
		}
	}

	CR_TRY_ASSIGN(
		Statement insert,
		writer.Prepare("INSERT INTO Users (Name, FoldedName, PasswordHash, State, CreatedTime) "
		               "VALUES (?1, ?2, ?3, 0, ?4)"));
	CR_TRY(insert.BindAll(name, folded.View(), password_hash, Depot::NowSeconds()));
	CR_TRY(insert.Run());

	return static_cast<UserId>(writer.GetLastInsertRowId());
}

} // namespace

Depot::~Depot()
{
	Close();
}

DepotResult<> Depot::OpenPool(StringView database_path, uint32 reader_count, bool create)
{
	CR_TRY(mPool.Open(database_path, reader_count < 1 ? 1 : reader_count, create));

	Result<uint32> migrated = 0;

	{
		DatabasePool::WriterAccess writer = mPool.AcquireWriter();
		migrated = MigrateDatabase(writer.Get(), GetDepotSchemaSteps());

		if (migrated.has_value())
		{
			Result<Statement> check = writer->Prepare(
				"SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' "
				"AND name IN ('OpenedByLockFile', 'RevisionsBySourceFile')");

			if (!check.has_value())
			{
				migrated = std::unexpected(std::move(check).error());
			}
			else if (Result<bool> has_row = check->Step(); !has_row.has_value())
			{
				migrated = std::unexpected(std::move(has_row).error());
			}
			else if (!*has_row || check->GetInt64(0) < 2)
			{
				check = Statement();
				Result<> indexed = writer->Execute(
					"CREATE INDEX IF NOT EXISTS OpenedByLockFile ON Opened (Workspace, LockFile) "
					"WHERE LockFile IS NOT NULL;"
					"CREATE INDEX IF NOT EXISTS RevisionsBySourceFile ON Revisions (SourceFile) "
					"WHERE SourceFile IS NOT NULL;");

				if (!indexed.has_value())
				{
					migrated = std::unexpected(std::move(indexed).error());
				}
			}
		}
	}

	if (!migrated.has_value())
	{
		mPool.Close();

		return DepotError(std::move(migrated).error());
	}

	return {};
}

DepotResult<DepotInitInfo> Depot::Init(
	StringView root,
	StringView admin_name,
	StringView admin_password_hash,
	uint32 reader_count)
{
	if (IsOpen())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The depot is already open");
	}

	const String meta_folder = JoinPath(root, kMetaFolder);
	const String database_path = JoinPath(meta_folder.View(), kDatabaseName);

	if (FileExists(database_path.View()))
	{
		return CR_MAKE_DEPOT_ERROR(AlreadyExists, "The server root {} already has a database", root);
	}

	CR_TRY(ValidateName("user", admin_name));
	CR_TRY(CreateFolders(meta_folder.View()));

	DepotResult<DepotInitInfo> info = InitDatabase(database_path.View(), admin_name, admin_password_hash, reader_count);

	if (!info.has_value())
	{
		Close();

		for (const StringView suffix : {StringView(""), StringView("-wal"), StringView("-shm")})
		{
			(void)RemoveFile(Format("{}{}", database_path, suffix).View());
		}

		return info;
	}

	mServerId = info->ServerId;

	return info;
}

DepotResult<DepotInitInfo> Depot::InitDatabase(
	StringView database_path,
	StringView admin_name,
	StringView admin_password_hash,
	uint32 reader_count)
{
	CR_TRY(OpenPool(database_path, reader_count, true));

	DepotInitInfo info;
	info.ServerId = UUID();

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));

	{
		CR_TRY_ASSIGN(
			Statement server,
			writer->Prepare("INSERT INTO Server (Key, ServerId, NextChange, CreatedTime) VALUES (1, ?1, 1, ?2)"));
		CR_TRY(server.BindAll(info.ServerId.ToString().View(), Depot::NowSeconds()));
		CR_TRY(server.Run());
	}

	CR_TRY_ASSIGN(info.Admin, InsertUser(writer.Get(), admin_name, admin_password_hash));

	{
		CR_TRY_ASSIGN(
			Statement permission,
			writer->Prepare("INSERT INTO Permissions (Position, Subject, IsGroup, Level, Pattern) VALUES (?1, ?2, 0, ?3, '//...')"));
		CR_TRY(permission.BindAll(int64(1), StringView("*"), static_cast<int64>(EPermissionLevel::Write)));
		CR_TRY(permission.Run());
		permission.Reset();
		CR_TRY(permission.BindAll(int64(2), admin_name, Depot::kAdministratorLevel));
		CR_TRY(permission.Run());
	}

	CR_TRY(transaction.Commit());

	return info;
}

DepotResult<> Depot::Open(StringView root, uint32 reader_count)
{
	if (IsOpen())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The depot is already open");
	}

	const String database_path = JoinPath(JoinPath(root, kMetaFolder).View(), kDatabaseName);

	if (!FileExists(database_path.View()))
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "The server root {} has no database", root);
	}

	CR_TRY(OpenPool(database_path.View(), reader_count, false));

	Result<Optional<UUID>> server_id = [&]() -> Result<Optional<UUID>> {
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Statement statement, reader->Prepare("SELECT ServerId FROM Server WHERE Key = 1"));
		CR_TRY_ASSIGN(const bool found, statement.Step());

		return found ? UUID::TryParse(statement.GetText(0)) : Optional<UUID>();
	}();

	if (!server_id.has_value() || !server_id->HasValue())
	{
		Close();

		return CR_MAKE_DEPOT_ERROR(Internal, "The database {} has no server id", database_path);
	}

	mServerId = **server_id;

	return {};
}

void Depot::Close()
{
	if (mPool.IsOpen())
	{
		mPool.Close();
	}

	mServerId = UUID::Invalid();
}

DepotResult<UserId> Depot::CreateUser(StringView name, StringView password_hash)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(const UserId user, InsertUser(writer.Get(), name, password_hash));
	CR_TRY(transaction.Commit());

	return user;
}

DepotResult<DepotUser> Depot::FindUser(StringView name)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare("SELECT Id, Name, PasswordHash, State, CreatedTime FROM Users WHERE FoldedName = ?1"));
	CR_TRY(statement.BindText(1, FoldPathCase(name).View()));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no user called {}", name);
	}

	return ReadUserRow(statement);
}

DepotResult<DepotUser> Depot::GetUser(UserId user)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare("SELECT Id, Name, PasswordHash, State, CreatedTime FROM Users WHERE Id = ?1"));
	CR_TRY(statement.BindId(1, user));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no user {}", user);
	}

	return ReadUserRow(statement);
}

DepotResult<IssuedToken> Depot::IssueToken(UserId user, uint64 expiry_time)
{
	ContentHash bytes;
	CR_TRY(FillSecureRandom(ByteView(reinterpret_cast<std::byte*>(bytes.Bytes), ContentHash::kSize)));

	IssuedToken token;
	token.Text = bytes.ToString();
	token.User = user;
	token.ExpiryTime = expiry_time;
	const ContentHash token_hash = HashContent(HashBlob(bytes));

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));

	{
		CR_TRY_ASSIGN(Statement existing, writer->Prepare("SELECT 1 FROM Users WHERE Id = ?1"));
		CR_TRY(existing.BindId(1, user));
		CR_TRY_ASSIGN(const bool found, existing.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no user {}", user);
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer->Prepare("INSERT INTO Tokens (Hash, User, CreatedTime, ExpiryTime) VALUES (?1, ?2, ?3, ?4)"));
		CR_TRY(insert.BindAll(HashBlob(token_hash), user, Depot::NowSeconds(), expiry_time));
		CR_TRY(insert.Run());
	}

	CR_TRY(transaction.Commit());

	return token;
}

DepotResult<UserId> Depot::ValidateToken(StringView token)
{
	CR_TRY_ASSIGN(const ContentHash token_hash, HashTokenText(token));

	return ValidateTokenHash(token_hash);
}

DepotResult<UserId> Depot::ValidateTokenHash(const ContentHash& token_hash)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(
		Statement statement,
		reader->Prepare("SELECT t.User, t.ExpiryTime, u.State FROM Tokens t JOIN Users u ON u.Id = t.User "
		                "WHERE t.Hash = ?1"));
	CR_TRY(statement.BindBlob(1, HashBlob(token_hash)));
	CR_TRY_ASSIGN(const bool found, statement.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(Unauthenticated, "The token is unknown or revoked");
	}

	if (statement.GetUInt64(1) <= Depot::NowSeconds())
	{
		return CR_MAKE_DEPOT_ERROR(Unauthenticated, "The token has expired");
	}

	if (static_cast<EUserState>(statement.GetInt64(2)) != EUserState::Active)
	{
		return CR_MAKE_DEPOT_ERROR(Unauthenticated, "The token's user is disabled");
	}

	return statement.GetId<UserId>(0);
}

DepotResult<bool> Depot::RevokeToken(StringView token)
{
	CR_TRY_ASSIGN(const ContentHash token_hash, HashTokenText(token));

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Statement statement, writer->Prepare("DELETE FROM Tokens WHERE Hash = ?1"));
	CR_TRY(statement.BindBlob(1, HashBlob(token_hash)));
	CR_TRY(statement.Run());

	return writer->GetNumChanges() > 0;
}

DepotResult<uint64> Depot::RevokeUserTokens(UserId user)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Statement statement, writer->Prepare("DELETE FROM Tokens WHERE User = ?1"));
	CR_TRY(statement.BindId(1, user));
	CR_TRY(statement.Run());

	return static_cast<uint64>(writer->GetNumChanges());
}

DepotResult<uint64> Depot::RemoveExpiredTokens()
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Statement statement, writer->Prepare("DELETE FROM Tokens WHERE ExpiryTime <= ?1"));
	CR_TRY(statement.BindUInt64(1, Depot::NowSeconds()));
	CR_TRY(statement.Run());

	return static_cast<uint64>(writer->GetNumChanges());
}

DepotResult<> Depot::SetUserState(UserId user, EUserState state)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Statement statement, writer->Prepare("UPDATE Users SET State = ?2 WHERE Id = ?1"));
	CR_TRY(statement.BindAll(user, static_cast<int64>(state)));
	CR_TRY(statement.Run());

	if (writer->GetNumChanges() == 0)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "There is no user {}", user);
	}

	return {};
}

DepotResult<> Depot::DisableUser(UserId user)
{
	return SetUserState(user, EUserState::Disabled);
}

DepotResult<bool> Depot::IsAdministrator(UserId user)
{
	String folded;

	{
		DatabasePool::ReaderAccess reader = mPool.AcquireReader();
		CR_TRY_ASSIGN(Statement found_user, reader->Prepare("SELECT FoldedName, State FROM Users WHERE Id = ?1"));
		CR_TRY(found_user.BindId(1, user));
		CR_TRY_ASSIGN(const bool found, found_user.Step());

		if (!found)
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "There is no user {}", user);
		}

		if (static_cast<EUserState>(found_user.GetInt64(1)) != EUserState::Active)
		{
			return false;
		}

		folded = String(found_user.GetText(0));
	}

	CR_TRY_ASSIGN(const PermissionsTable table, GetPermissions());

	return table.IsAdministratorFolded(folded.View());
}

} // namespace CR

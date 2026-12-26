// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Database/Database.hpp>

#include <Core/Characters.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Database/DatabaseStatementCache.hpp>

#include <sqlite3.h>

#include <limits>
#include <utility>

namespace CR {

namespace {

constexpr int32 kBackupBusyRetries = 500;
constexpr int32 kBackupBusySleepMs = 10;

bool IsCacheableSql(StringView sql)
{
	const StringView trimmed = sql.Trimmed();

	if (trimmed.Size() < 4)
	{
		return false;
	}

	const auto starts_with = [&](StringView keyword) {
		return trimmed.Size() > keyword.Size() &&
		       EqualsIgnoreAsciiCase(trimmed.Substring(0, keyword.Size()), keyword) &&
		       (trimmed[keyword.Size()] == ' ' || trimmed[keyword.Size()] == '\t' || trimmed[keyword.Size()] == '\n' ||
		        trimmed[keyword.Size()] == '(');
	};

	return starts_with("SELECT") || starts_with("INSERT") || starts_with("UPDATE") || starts_with("DELETE") ||
	       starts_with("WITH");
}

} // namespace

Database::Database(Database&& other) noexcept
	: mpHandle(std::exchange(other.mpHandle, nullptr)),
	  mpStatementCache(std::exchange(other.mpStatementCache, nullptr)),
	  mPath(std::move(other.mPath)),
	  mbReadOnly(std::exchange(other.mbReadOnly, false))
{
}

Database& Database::operator=(Database&& other) noexcept
{
	if (this != &other)
	{
		Close();
		mpHandle = std::exchange(other.mpHandle, nullptr);
		mpStatementCache = std::exchange(other.mpStatementCache, nullptr);
		mPath = std::move(other.mPath);
		mbReadOnly = std::exchange(other.mbReadOnly, false);
	}

	return *this;
}

Database::~Database()
{
	Close();
}

Result<Database> Database::Open(StringView path, EDatabaseOpenFlags flags)
{
	const bool read_only = HasAnyFlag(flags, EDatabaseOpenFlags::ReadOnly);
	const bool create = HasAnyFlag(flags, EDatabaseOpenFlags::Create);

	if (read_only && create)
	{
		return CR_MAKE_ERROR("Can't create the database {} read-only", path);
	}

	int32 open_flags = SQLITE_OPEN_NOMUTEX;
	open_flags |= read_only ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE;
	open_flags |= create ? SQLITE_OPEN_CREATE : 0;

	Database database;
	database.mPath = String(path);
	database.mbReadOnly = read_only;
	const int32 code = sqlite3_open_v2(database.mPath.CStr(), &database.mpHandle, open_flags, nullptr);

	if (code != SQLITE_OK)
	{
		const String message(
			StringView(database.mpHandle != nullptr ? sqlite3_errmsg(database.mpHandle) : sqlite3_errstr(code)));

		return CR_MAKE_ERROR("Can't open the database {}: {}", path, message);
	}

	database.mpStatementCache = new DatabaseStatementCache();
	CR_TRY(database.Configure());

	return database;
}

Result<> Database::Configure()
{
	(void)sqlite3_extended_result_codes(mpHandle, 1);
	(void)sqlite3_busy_timeout(mpHandle, kBusyTimeoutMs);

	if (!mbReadOnly)
	{
		CR_TRY_ASSIGN(Statement journal, Prepare("PRAGMA journal_mode=WAL"));
		CR_TRY_ASSIGN(const bool has_row, journal.Step());

		if (!has_row || journal.GetText(0) != StringView("wal"))
		{
			return CR_MAKE_ERROR("Can't switch the database {} to WAL mode", GetPath());
		}
	}

	CR_TRY(Execute("PRAGMA foreign_keys=ON; PRAGMA synchronous=NORMAL; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-16384;"));

	return {};
}

void Database::Close()
{
	if (mpStatementCache != nullptr)
	{
		mpStatementCache->ClearAndDeactivate();
		mpStatementCache->Release();
		mpStatementCache = nullptr;
	}

	if (mpHandle != nullptr)
	{
		(void)sqlite3_close_v2(mpHandle);
		mpHandle = nullptr;
	}
}

Result<> Database::Execute(StringView sql)
{
	if (mpStatementCache != nullptr)
	{
		mpStatementCache->Clear();
	}

	const String text(sql);
	char* message = nullptr;
	const int32 code = sqlite3_exec(mpHandle, text.CStr(), nullptr, nullptr, &message);

	if (code != SQLITE_OK)
	{
		const String reason(StringView(message != nullptr ? message : sqlite3_errstr(code)));
		sqlite3_free(message);

		return CR_MAKE_ERROR("{} in SQL: {}", reason, sql);
	}

	return {};
}

Result<Statement> Database::Prepare(StringView sql)
{
	if (sql.Size() >= static_cast<size_t>(std::numeric_limits<int32>::max()))
	{
		return CR_MAKE_ERROR("The SQL is too long to prepare: {}", sql.Substring(0, 64));
	}

	const bool cacheable = mpStatementCache != nullptr && IsCacheableSql(sql);

	if (cacheable)
	{
		String cached_sql;

		if (sqlite3_stmt* cached = mpStatementCache->Take(sql, cached_sql); cached != nullptr)
		{
			return Statement(cached, mpHandle, mpStatementCache, std::move(cached_sql));
		}
	}

	sqlite3_stmt* handle = nullptr;
	const char* tail = nullptr;
	const int32 code = sqlite3_prepare_v2(mpHandle, sql.Data(), static_cast<int32>(sql.Size()), &handle, &tail);

	if (code != SQLITE_OK)
	{
		(void)sqlite3_finalize(handle);

		return CR_MAKE_ERROR("{} in SQL: {}", sqlite3_errmsg(mpHandle), sql);
	}

	if (handle == nullptr)
	{
		return CR_MAKE_ERROR("There is no statement in SQL: {}", sql);
	}

	const char* const end = sql.Data() + sql.Size();

	while (tail < end)
	{
		const int32 tail_size = static_cast<int32>(end - tail);
		sqlite3_stmt* extra = nullptr;
		const char* next_tail = nullptr;
		const int32 extra_code = sqlite3_prepare_v2(mpHandle, tail, tail_size, &extra, &next_tail);
		(void)sqlite3_finalize(extra);

		if (extra_code != SQLITE_OK || extra != nullptr)
		{
			(void)sqlite3_finalize(handle);

			return CR_MAKE_ERROR("Only one statement can be prepared at a time in SQL: {}", sql);
		}

		if (next_tail == nullptr || next_tail <= tail)
		{
			break;
		}

		tail = next_tail;
	}

	return Statement(handle, mpHandle, cacheable ? mpStatementCache : nullptr, cacheable ? String(sql) : String());
}

int64 Database::GetLastInsertRowId() const
{
	return sqlite3_last_insert_rowid(mpHandle);
}

int64 Database::GetNumChanges() const
{
	return sqlite3_changes64(mpHandle);
}

Result<> Database::BackupTo(StringView path)
{
	const String temp_path = Format("{}.{}.tmp", path, UUID().ToString());
	sqlite3* destination = nullptr;
	const int32 open_code = sqlite3_open_v2(
		temp_path.CStr(),
		&destination,
		SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
		nullptr);

	if (open_code != SQLITE_OK)
	{
		const String message(StringView(destination != nullptr ? sqlite3_errmsg(destination) : sqlite3_errstr(open_code)));
		(void)sqlite3_close_v2(destination);
		(void)RemoveFile(temp_path.View());

		return CR_MAKE_ERROR("Can't open the backup {}: {}", path, message);
	}

	sqlite3_backup* backup = sqlite3_backup_init(destination, "main", mpHandle, "main");

	if (backup == nullptr)
	{
		const String message(StringView(sqlite3_errmsg(destination)));
		(void)sqlite3_close_v2(destination);
		(void)RemoveFile(temp_path.View());

		return CR_MAKE_ERROR("Can't back up {} to {}: {}", GetPath(), path, message);
	}

	int32 code = SQLITE_OK;

	for (int32 attempt = 0; attempt <= kBackupBusyRetries; ++attempt)
	{
		code = sqlite3_backup_step(backup, -1);

		if (code != SQLITE_BUSY && code != SQLITE_LOCKED)
		{
			break;
		}

		if (attempt < kBackupBusyRetries)
		{
			(void)sqlite3_sleep(kBackupBusySleepMs);
		}
	}

	const int32 finish_code = sqlite3_backup_finish(backup);
	const String message(StringView(
		finish_code == SQLITE_OK && code != SQLITE_DONE ? sqlite3_errstr(code) : sqlite3_errmsg(destination)));
	const int32 close_code = sqlite3_close_v2(destination);

	if (code != SQLITE_DONE || finish_code != SQLITE_OK || close_code != SQLITE_OK)
	{
		(void)RemoveFile(temp_path.View());

		return CR_MAKE_ERROR("Can't back up {} to {}: {}", GetPath(), path, message);
	}

	if (Result<> renamed = RenameFile(temp_path.View(), path); !renamed.has_value())
	{
		(void)RemoveFile(temp_path.View());

		return CR_MAKE_ERROR("Can't move the backup into {}: {}", path, renamed.error().Message());
	}

	return {};
}

} // namespace CR

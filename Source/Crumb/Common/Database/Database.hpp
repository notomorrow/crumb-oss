// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <Crumb/Common/Database/Statement.hpp>

struct sqlite3;

namespace CR {

class DatabaseStatementCache;

CR_DECLARE_FLAGS(EDatabaseOpenFlags, None = 0x0, ReadOnly = 0x1, Create = 0x2);

class Database
{
public:
	static constexpr int32 kBusyTimeoutMs = 5000;

	Database() = default;
	Database(Database&& other) noexcept;
	Database& operator=(Database&& other) noexcept;
	Database(const Database&) = delete;
	Database& operator=(const Database&) = delete;

	~Database();

	static Result<Database> Open(StringView path, EDatabaseOpenFlags flags = EDatabaseOpenFlags::None);

	CR_FORCEINLINE bool IsOpen() const
	{
		return mpHandle != nullptr;
	}

	CR_FORCEINLINE bool IsReadOnly() const
	{
		return mbReadOnly;
	}

	CR_FORCEINLINE StringView GetPath() const
	{
		return mPath.View();
	}

	void Close();

	Result<> Execute(StringView sql);
	Result<Statement> Prepare(StringView sql);

	int64 GetLastInsertRowId() const;
	int64 GetNumChanges() const;

	Result<> BackupTo(StringView path);

private:
	Result<> Configure();

private:
	sqlite3* mpHandle = nullptr;
	DatabaseStatementCache* mpStatementCache = nullptr;
	String mPath;
	bool mbReadOnly = false;
};

} // namespace CR

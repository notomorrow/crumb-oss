// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

#include <atomic>

struct sqlite3_stmt;

namespace CR {

class DatabaseStatementCache
{
public:
	static constexpr size_t kMaxEntries = 64;

	void Retain();
	void Release();

	sqlite3_stmt* Take(StringView sql, String& out_sql);
	void Return(String&& sql, sqlite3_stmt* handle);

	void Clear();
	void ClearAndDeactivate();

private:
	struct Entry
	{
		uint64 Hash = 0;
		String Sql;
		sqlite3_stmt* pHandle = nullptr;
	};

	std::atomic<uint32> mRefCount = 1;
	bool mbActive = true;
	Array<Entry> mEntries;
};

} // namespace CR

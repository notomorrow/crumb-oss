// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Database/Statement.hpp>

#include <Core/Format.hpp>

#include <sqlite3.h>

#include <bit>
#include <utility>

namespace CR {

namespace {

const sqlite3_destructor_type kCopyBoundValue = reinterpret_cast<sqlite3_destructor_type>(static_cast<intptr_t>(-1));

constexpr char kEmptyValue[1] = {};

} // namespace

Statement::Statement(sqlite3_stmt* handle, sqlite3* database) : mpHandle(handle), mpDatabase(database) {}

Statement::Statement(Statement&& other) noexcept
	: mpHandle(std::exchange(other.mpHandle, nullptr)),
	  mpDatabase(std::exchange(other.mpDatabase, nullptr))
{
}

Statement& Statement::operator=(Statement&& other) noexcept
{
	if (this != &other)
	{
		(void)sqlite3_finalize(mpHandle);
		mpHandle = std::exchange(other.mpHandle, nullptr);
		mpDatabase = std::exchange(other.mpDatabase, nullptr);
	}

	return *this;
}

Statement::~Statement()
{
	(void)sqlite3_finalize(mpHandle);
}

StringView Statement::GetSql() const
{
	return StringView(mpHandle == nullptr ? "" : sqlite3_sql(mpHandle));
}

Result<> Statement::CheckBind(int32 code, int32 index) const
{
	if (code != SQLITE_OK)
	{
		return CR_MAKE_ERROR(
			"Can't bind parameter {}: {} in SQL: {}",
			index,
			sqlite3_errstr(code),
			GetSql());
	}

	return {};
}

Result<> Statement::BindInt64(int32 index, int64 value)
{
	return CheckBind(sqlite3_bind_int64(mpHandle, index, value), index);
}

Result<> Statement::BindUInt64(int32 index, uint64 value)
{
	return CheckBind(sqlite3_bind_int64(mpHandle, index, std::bit_cast<int64>(value)), index);
}

Result<> Statement::BindDouble(int32 index, double value)
{
	return CheckBind(sqlite3_bind_double(mpHandle, index, value), index);
}

Result<> Statement::BindText(int32 index, StringView text)
{
	const char* data = text.IsEmpty() ? kEmptyValue : text.Data();

	return CheckBind(
		sqlite3_bind_text64(mpHandle, index, data, text.Size(), kCopyBoundValue, SQLITE_UTF8),
		index);
}

Result<> Statement::BindBlob(int32 index, ConstByteView bytes)
{
	const void* data = bytes.IsEmpty() ? static_cast<const void*>(kEmptyValue) : bytes.Data();

	return CheckBind(sqlite3_bind_blob64(mpHandle, index, data, bytes.Size(), kCopyBoundValue), index);
}

Result<> Statement::BindNull(int32 index)
{
	return CheckBind(sqlite3_bind_null(mpHandle, index), index);
}

Result<bool> Statement::Step()
{
	const int32 code = sqlite3_step(mpHandle);

	if (code == SQLITE_ROW)
	{
		return true;
	}

	if (code == SQLITE_DONE)
	{
		return false;
	}

	return CR_MAKE_ERROR("{} in SQL: {}", sqlite3_errmsg(mpDatabase), GetSql());
}

Result<> Statement::Run()
{
	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, Step());

		if (!has_row)
		{
			return {};
		}
	}
}

void Statement::Reset()
{
	(void)sqlite3_reset(mpHandle);
}

void Statement::ClearBindings()
{
	(void)sqlite3_clear_bindings(mpHandle);
}

int32 Statement::GetColumnCount() const
{
	return sqlite3_column_count(mpHandle);
}

bool Statement::IsColumnNull(int32 column) const
{
	return sqlite3_column_type(mpHandle, column) == SQLITE_NULL;
}

int64 Statement::GetInt64(int32 column) const
{
	return sqlite3_column_int64(mpHandle, column);
}

uint64 Statement::GetUInt64(int32 column) const
{
	return std::bit_cast<uint64>(static_cast<int64>(sqlite3_column_int64(mpHandle, column)));
}

double Statement::GetDouble(int32 column) const
{
	return sqlite3_column_double(mpHandle, column);
}

StringView Statement::GetText(int32 column) const
{
	const unsigned char* text = sqlite3_column_text(mpHandle, column);
	const int32 size = sqlite3_column_bytes(mpHandle, column);

	if (text == nullptr)
	{
		return StringView();
	}

	return StringView(reinterpret_cast<const char*>(text), static_cast<size_t>(size));
}

ConstByteView Statement::GetBlob(int32 column) const
{
	const void* bytes = sqlite3_column_blob(mpHandle, column);
	const int32 size = sqlite3_column_bytes(mpHandle, column);

	if (bytes == nullptr)
	{
		return ConstByteView();
	}

	return ConstByteView(static_cast<const std::byte*>(bytes), static_cast<size_t>(size));
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

#include <concepts>
#include <cstddef>
#include <type_traits>

struct sqlite3;
struct sqlite3_stmt;

namespace CR {

class DatabaseStatementCache;

template <typename T>
concept IsStrictId = std::is_scoped_enum_v<T> && std::same_as<std::underlying_type_t<T>, uint64>;

class Statement
{
public:
	Statement() = default;
	Statement(Statement&& other) noexcept;
	Statement& operator=(Statement&& other) noexcept;
	Statement(const Statement&) = delete;
	Statement& operator=(const Statement&) = delete;
	~Statement();

	CR_FORCEINLINE bool IsValid() const
	{
		return mpHandle != nullptr;
	}

	StringView GetSql() const;

	Result<> BindInt64(int32 index, int64 value);
	Result<> BindUInt64(int32 index, uint64 value);
	Result<> BindDouble(int32 index, double value);

	Result<> BindText(int32 index, StringView text);

	Result<> BindBlob(int32 index, ConstByteView bytes);

	Result<> BindNull(int32 index);

	template <IsStrictId T>
	Result<> BindId(int32 index, T id)
	{
		return BindUInt64(index, static_cast<uint64>(id));
	}

	template <typename T>
	Result<> Bind(int32 index, const T& value)
	{
		using Type = std::remove_cvref_t<T>;

		if constexpr (IsStrictId<Type>)
		{
			return BindId(index, value);
		}
		else if constexpr (std::same_as<Type, std::nullptr_t>)
		{
			return BindNull(index);
		}
		else if constexpr (std::same_as<Type, bool> || std::signed_integral<Type>)
		{
			return BindInt64(index, static_cast<int64>(value));
		}
		else if constexpr (std::unsigned_integral<Type>)
		{
			return BindUInt64(index, static_cast<uint64>(value));
		}
		else if constexpr (std::floating_point<Type>)
		{
			return BindDouble(index, static_cast<double>(value));
		}
		else if constexpr (std::convertible_to<const Type&, ConstByteView>)
		{
			return BindBlob(index, ConstByteView(value));
		}
		else
		{
			static_assert(std::convertible_to<const Type&, StringView>, "The statement can't bind this type");

			return BindText(index, StringView(value));
		}
	}

	template <typename... Ts>
	Result<> BindAll(const Ts&... values)
	{
		int32 index = 0;
		Result<> result;
		(void)((result = Bind(++index, values), result.has_value()) && ...);

		return result;
	}

	Result<bool> Step();

	Result<> Run();

	void Reset();

	void ClearBindings();

	int32 GetColumnCount() const;

	bool IsColumnNull(int32 column) const;
	int64 GetInt64(int32 column) const;
	uint64 GetUInt64(int32 column) const;
	double GetDouble(int32 column) const;

	StringView GetText(int32 column) const;

	ConstByteView GetBlob(int32 column) const;

	template <IsStrictId T>
	T GetId(int32 column) const
	{
		return static_cast<T>(GetUInt64(column));
	}

private:
	friend class Database;

	Statement(sqlite3_stmt* handle, sqlite3* database, DatabaseStatementCache* cache = nullptr, String sql = {});

	void Release();

	Result<> CheckBind(int32 code, int32 index) const;

	sqlite3_stmt* mpHandle = nullptr;
	sqlite3* mpDatabase = nullptr;
	DatabaseStatementCache* mpCache = nullptr;
	String mCachedSql;
};

} // namespace CR

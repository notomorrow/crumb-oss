// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Hash.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

#include <format>

namespace CR {

struct UUID
{
	uint64 Data0;
	uint64 Data1;

	constexpr UUID(uint64 data0, uint64 data1) : Data0(data0), Data1(data1) {}

	UUID();

	explicit UUID(StringView text);

	static Optional<UUID> TryParse(StringView text);

	static UUID FromName(StringView name);

	CR_FORCEINLINE static constexpr UUID Invalid()
	{
		return UUID(0, 0);
	}

	constexpr bool operator==(const UUID& other) const = default;

	CR_FORCEINLINE constexpr bool operator<(const UUID& other) const
	{
		return Data0 < other.Data0 || (Data0 == other.Data0 && Data1 < other.Data1);
	}

	CR_FORCEINLINE constexpr bool operator>(const UUID& other) const
	{
		return other < *this;
	}

	CR_FORCEINLINE constexpr bool operator<=(const UUID& other) const
	{
		return !(other < *this);
	}

	CR_FORCEINLINE constexpr bool operator>=(const UUID& other) const
	{
		return !(*this < other);
	}

	static constexpr size_t kTextLength = 36;

	String ToString() const;

	void WriteText(char (&out_text)[kTextLength]) const;

	CR_FORCEINLINE constexpr uint64 GetHash() const
	{
		return HashCombine(Data0, Data1);
	}
};

} // namespace CR

template <>
struct std::formatter<CR::UUID, char> : std::formatter<std::string_view, char>
{
	template <typename FormatContext>
	auto format(const CR::UUID& id, FormatContext& context) const
	{
		char text[CR::UUID::kTextLength];
		id.WriteText(text);

		return std::formatter<std::string_view, char>::format(std::string_view(text, sizeof(text)), context);
	}
};

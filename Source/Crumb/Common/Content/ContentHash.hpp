// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

#include <format>
#include <string_view>

namespace CR {

struct ContentHash
{
	static constexpr size_t kSize = 32;
	static constexpr size_t kTextLength = kSize * 2;

public:
	uint8 Bytes[kSize] = {};

public:
	static Optional<ContentHash> TryParse(StringView text);

	constexpr bool operator==(const ContentHash& other) const
	{
		for (size_t index = 0; index < kSize; ++index)
		{
			if (Bytes[index] != other.Bytes[index])
			{
				return false;
			}
		}

		return true;
	}

	constexpr bool operator<(const ContentHash& other) const
	{
		for (size_t index = 0; index < kSize; ++index)
		{
			if (Bytes[index] != other.Bytes[index])
			{
				return Bytes[index] < other.Bytes[index];
			}
		}

		return false;
	}

	constexpr bool IsZero() const
	{
		return *this == ContentHash{};
	}

	CR_FORCEINLINE constexpr uint64 GetHash() const
	{
		uint64 value = 0;

		for (size_t index = 0; index < sizeof(uint64); ++index)
		{
			value |= static_cast<uint64>(Bytes[index]) << (index * 8);
		}

		return value;
	}

	String ToString() const;

	void WriteText(char (&out_text)[kTextLength]) const;
};

} // namespace CR

template <>
struct std::formatter<CR::ContentHash, char> : std::formatter<std::string_view, char>
{
	template <typename FormatContext>
	auto format(const CR::ContentHash& hash, FormatContext& context) const
	{
		char text[CR::ContentHash::kTextLength];
		hash.WriteText(text);

		return std::formatter<std::string_view, char>::format(std::string_view(text, sizeof(text)), context);
	}
};

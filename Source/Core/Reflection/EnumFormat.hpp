// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Reflection/Enum.hpp>

#include <format>
#include <string_view>

template <CR::IsDeclaredEnum E>
struct std::formatter<E, char> : std::formatter<std::string_view, char>
{
	template <typename FormatContext>
	auto format(E value, FormatContext& context) const
	{
		const CR::Enum<E>& info = CR::GetEnum<E>();
		const CR::StringView name = info.NameOf(value);

		if (!name.IsEmpty())
		{
			return std::formatter<std::string_view, char>::format(name, context);
		}

		const CR::String text = info.ToString(value);

		return std::formatter<std::string_view, char>::format(text.View(), context);
	}
};

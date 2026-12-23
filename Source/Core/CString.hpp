// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Memory/Memory.hpp>
#include <Core/Types.hpp>

#include <cstring>

namespace CR {

constexpr size_t CStringLength(const char* chars)
{
	if consteval
	{
		size_t length = 0;

		while (chars[length] != '\0')
		{
			++length;
		}

		return length;
	}
	else
	{
		return std::strlen(chars);
	}
}

constexpr int32 CompareChars(const char* left, const char* right, size_t count)
{
	if consteval
	{
		for (size_t i = 0; i < count; ++i)
		{
			const uint8 a = static_cast<uint8>(left[i]);
			const uint8 b = static_cast<uint8>(right[i]);

			if (a != b)
			{
				return a < b ? -1 : 1;
			}
		}

		return 0;
	}
	else
	{
		return count == 0 ? 0 : Memory::Compare(left, right, count);
	}
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Memory/Memory.hpp>
#include <Core/Types.hpp>

using namespace CR;

TEST_CASE("Memory::Compare orders by the first differing byte and finds nothing to compare in zero bytes")
{
	const uint8 low[4] = {1, 2, 3, 4};
	const uint8 high[4] = {1, 2, 9, 0};

	CHECK(Memory::Compare(low, low, sizeof(low)) == 0);
	CHECK(Memory::Compare(low, high, sizeof(low)) < 0);
	CHECK(Memory::Compare(high, low, sizeof(low)) > 0);
	CHECK(Memory::Compare(low, high, 2) == 0);
	CHECK(Memory::Compare(low, high, 0) == 0);
}

TEST_CASE("Memory::Zero clears the bytes it is given and returns the destination")
{
	uint8 bytes[6] = {1, 2, 3, 4, 5, 6};

	CHECK(Memory::Zero(bytes + 1, 4) == bytes + 1);
	CHECK(bytes[0] == 1);
	CHECK(bytes[1] == 0);
	CHECK(bytes[4] == 0);
	CHECK(bytes[5] == 6);
}

TEST_CASE("Memory::Garble fills freed memory with its byte in the configurations used for debugging")
{
	uint8 bytes[4] = {1, 2, 3, 4};
	Memory::Garble(bytes, 3);

	if constexpr (Memory::kGarbleEnabled)
	{
		CHECK(bytes[0] == Memory::kGarbleByte);
		CHECK(bytes[2] == Memory::kGarbleByte);
	}
	else
	{
		CHECK(bytes[0] == 1);
	}

	CHECK(bytes[3] == 4);
	Memory::Garble(nullptr, 0);
}

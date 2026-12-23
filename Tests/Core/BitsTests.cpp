// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Bits.hpp>

#include <doctest/doctest.h>

using namespace CR;

static_assert(sizeof(CacheLinePadded<uint8>) == kCacheLineSize, "A small value is padded to one cache line");
static_assert(sizeof(CacheLinePadded<uint64[8]>) == kCacheLineSize, "A value of one cache line gets no padding");
static_assert(sizeof(CacheLinePadded<uint8[65]>) == 2 * kCacheLineSize, "A value past one line is padded to two");

static_assert(DivideRoundUp(0, 8) == 0);
static_assert(DivideRoundUp(1, 8) == 1);
static_assert(DivideRoundUp(8, 8) == 1);
static_assert(DivideRoundUp(9, 8) == 2);
static_assert(DivideRoundUp(7, 1) == 7);
static_assert(DivideRoundUp(0xFFFFFFFFu, 8) == 0x20000000u, "No overflow at the top of the range");
static_assert(DivideRoundUp(0xFFFFFFFFu, 0xFFFFFFFFu) == 1);

static_assert(FloorLog2(1) == 0);
static_assert(FloorLog2(2) == 1);
static_assert(FloorLog2(3) == 1);
static_assert(FloorLog2(256) == 8);
static_assert(FloorLog2(~uint64(0)) == 63);

TEST_CASE("FloorLog2 returns the highest set bit for every power of two and its neighbours")
{
	for (uint32 bit = 1; bit < 64; ++bit)
	{
		const uint64 power = uint64(1) << bit;

		CHECK(FloorLog2(power) == bit);
		CHECK(FloorLog2(power - 1) == bit - 1);
		CHECK(FloorLog2(power + 1) == bit);
	}
}

TEST_CASE("CacheLinePadded keeps its value at the start")
{
	CacheLinePadded<uint32> padded;
	padded.Value = 7;

	CHECK(reinterpret_cast<const void*>(&padded) == reinterpret_cast<const void*>(&padded.Value));
	CHECK(padded.Value == 7);
}

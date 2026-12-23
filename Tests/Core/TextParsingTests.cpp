// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Reflection/Enum.hpp>
#include <Core/TextParsing.hpp>

#include <limits>

namespace CR {

CR_DECLARE_ENUM_TYPED(ETextParsingUnsigned, uint8, Low = 1, High = 0x10);
CR_DECLARE_ENUM_TYPED(ETextParsingSigned, int8, Below = -5, Above = 5);

} // namespace CR

using namespace CR;

TEST_CASE("Integer text reads as from_chars does after an optional 0x")
{
	int32 value = 0;
	uint32 unsigned_value = 0;

	CHECK(ParseIntegerText("0x10", value));
	CHECK(value == 16);
	CHECK(ParseIntegerText("0x-5", value));
	CHECK(value == -5);
	CHECK(ParseIntegerText("-12", value));
	CHECK(value == -12);
	CHECK_FALSE(ParseIntegerText("-0x10", value));
	CHECK_FALSE(ParseIntegerText("-0", unsigned_value));
	CHECK_FALSE(ParseIntegerText("0x-5", unsigned_value));
	CHECK_FALSE(ParseIntegerText("0x", value));
	CHECK_FALSE(ParseIntegerText("4294967296", unsigned_value));
}

TEST_CASE("Enum numbers parse as from_chars reads them after an optional 0x")
{
	const Enum<ETextParsingUnsigned>& unsigned_info = GetEnum<ETextParsingUnsigned>();
	const Enum<ETextParsingSigned>& signed_info = GetEnum<ETextParsingSigned>();

	CHECK(unsigned_info.FromString("0x10").value() == ETextParsingUnsigned::High);
	CHECK_FALSE(unsigned_info.FromString("-0").has_value());
	CHECK_FALSE(unsigned_info.FromString("-0x10").has_value());
	CHECK(signed_info.FromString("0x-5").value() == ETextParsingSigned::Below);
	CHECK(signed_info.FromString("-5").value() == ETextParsingSigned::Below);
	CHECK_FALSE(signed_info.FromString("-0x5").has_value());
}

TEST_CASE("A clamped integer read clamps integers wider than 64 bits by sign")
{
	uint64 bits = 0;
	bool clamped = false;

	CHECK(ParseClampedInteger("99999999999999999999", false, 0, 255, bits, clamped));
	CHECK(bits == 255);
	CHECK(clamped);

	clamped = false;
	CHECK(ParseClampedInteger("-99999999999999999999", false, -128, 127, bits, clamped));
	CHECK(int64(bits) == -128);
	CHECK(clamped);

	for (const char* below_int64 : {"-9223372036854775809", "-10000000000000000000", "-0x8000000000000001"})
	{
		clamped = false;
		CHECK(ParseClampedInteger(below_int64, false, std::numeric_limits<int64>::min(), 127, bits, clamped));
		CHECK(int64(bits) == std::numeric_limits<int64>::min());
		CHECK(clamped);
	}

	clamped = false;
	CHECK(ParseClampedInteger("0x1FFFFFFFFFFFFFFFF", false, 0, 255, bits, clamped));
	CHECK(bits == 255);
	CHECK(clamped);

	clamped = false;
	CHECK_FALSE(ParseClampedInteger("99999999999999999999x", false, 0, 255, bits, clamped));
	CHECK_FALSE(clamped);
}

TEST_CASE("A clamped integer read flags a float as clamped only when its whole part is out of range")
{
	uint64 bits = 1;
	bool clamped = false;

	CHECK(ParseClampedInteger("-0.5", true, 0, 255, bits, clamped));
	CHECK(bits == 0);
	CHECK_FALSE(clamped);

	CHECK(ParseClampedInteger("-128.5", true, -128, 127, bits, clamped));
	CHECK(int64(bits) == -128);
	CHECK_FALSE(clamped);

	CHECK(ParseClampedInteger("255.9", true, 0, 255, bits, clamped));
	CHECK(bits == 255);
	CHECK_FALSE(clamped);

	CHECK(ParseClampedInteger("-1.0", true, 0, 255, bits, clamped));
	CHECK(bits == 0);
	CHECK(clamped);
}

TEST_CASE("AppendWithSeparator inserts its separator only when the list is non-empty")
{
	String list;

	AppendWithSeparator(list, ", ", "alpha");
	CHECK(list == "alpha");

	AppendWithSeparator(list, ", ", "beta");
	CHECK(list == "alpha, beta");

	AppendWithSeparator(list, " / ", "gamma");
	CHECK(list == "alpha, beta / gamma");

	const StringView parts[] = {"one", "two", "three"};
	CHECK(JoinWithSpaces(parts) == "one two three");
	CHECK(JoinWithSpaces(Span<const StringView>()).IsEmpty());
}

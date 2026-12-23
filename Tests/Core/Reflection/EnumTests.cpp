// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Reflection/Enum.hpp>
#include <Core/Reflection/EnumFormat.hpp>

#include <format>
#include <type_traits>

namespace CR {

CR_DECLARE_ENUM(ETestDevice, Desktop, Laptop, Handheld);
CR_DECLARE_ENUM(ETestSparse, Low = 2, Mid, High = 10, Top = 0x20);
CR_DECLARE_ENUM(ETestAlias, First, Second, CR_ALIAS(Other) = 1, Third = 7);
CR_DECLARE_ENUM_TYPED(ETestSigned, int8, Below = -3, Zero = 0, Above = 5);
CR_DECLARE_FLAGS(ETestFlags, None = 0x0, Fizz = 0x1, Buzz = 0x4, Both = 0x8, CR_ALIAS(Mixed) = Fizz | Buzz);
CR_DECLARE_FLAGS_TYPED(ETestWide, uint64, Low = 1ull << 0, High = 1ull << 40);
CR_DECLARE_ENUM(ETestOne, Only);

CR_DECLARE_ENUM(
	ETestMany,
	E00,
	E01,
	E02,
	E03,
	E04,
	E05,
	E06,
	E07,
	E08,
	E09,
	E10,
	E11,
	E12,
	E13,
	E14,
	E15,
	E16,
	E17,
	E18,
	E19,
	E20,
	E21,
	E22,
	E23,
	E24,
	E25,
	E26,
	E27,
	E28,
	E29,
	E30,
	E31,
	E32,
	E33,
	E34,
	E35,
	E36,
	E37,
	E38,
	E39,
	E40,
	E41,
	E42,
	E43,
	E44,
	E45,
	E46,
	E47,
	E48,
	E49,
	E50,
	E51,
	E52,
	E53,
	E54,
	E55,
	E56,
	E57,
	E58,
	E59,
	E60,
	E61,
	E62,
	E63,
	E64,
	E65,
	E66,
	E67,
	E68,
	E69,
	E70,
	E71,
	E72,
	E73,
	E74,
	E75,
	E76,
	E77,
	E78,
	E79,
	E80,
	E81,
	E82,
	E83,
	E84,
	E85,
	E86,
	E87,
	E88,
	E89,
	E90,
	E91,
	E92,
	E93,
	E94,
	E95,
	E96,
	E97,
	E98,
	E99);

static_assert(std::is_same_v<std::underlying_type_t<ETestDevice>, uint32>);
static_assert(std::is_same_v<std::underlying_type_t<ETestSigned>, int8>);
static_assert(IsDeclaredEnum<ETestDevice>);
static_assert(IsDeclaredFlags<ETestFlags>);
static_assert(!IsDeclaredFlags<ETestDevice>);
static_assert(!IsDeclaredEnum<int>);
static_assert(GetEnum<ETestDevice>().Count() == 3);
static_assert(GetEnum<ETestSparse>().Count() == 4);
static_assert(GetEnum<ETestMany>().Count() == 100);
static_assert(GetEnum<ETestSparse>().NameOf(ETestSparse::Mid) == StringView("Mid"));
static_assert((ETestFlags::Fizz | ETestFlags::Buzz) == ETestFlags::Mixed);

TEST_CASE("Plain enums list their names in declaration order")
{
	const Enum<ETestDevice>& info = GetEnum<ETestDevice>();

	REQUIRE(info.Count() == 3);
	CHECK(info[0].Name == StringView("Desktop"));
	CHECK(info[1].Name == StringView("Laptop"));
	CHECK(info[2].Name == StringView("Handheld"));
	CHECK(info[2].Value == ETestDevice::Handheld);
	CHECK(info.TypeName() == StringView("ETestDevice"));
	CHECK(!info.IsFlags());
}

TEST_CASE("Explicit values stay out of the names and implicit entries continue from them")
{
	const Enum<ETestSparse>& info = GetEnum<ETestSparse>();

	REQUIRE(info.Count() == 4);
	CHECK(info[0].Name == StringView("Low"));
	CHECK(info[1].Name == StringView("Mid"));
	CHECK(info[2].Name == StringView("High"));
	CHECK(info[3].Name == StringView("Top"));
	CHECK(std::to_underlying(info[0].Value) == 2);
	CHECK(std::to_underlying(info[1].Value) == 3);
	CHECK(std::to_underlying(info[2].Value) == 10);
	CHECK(std::to_underlying(info[3].Value) == 0x20);
	CHECK(info[0].bExplicitValue);
	CHECK(!info[1].bExplicitValue);
}

TEST_CASE("Names and values look each other up")
{
	const Enum<ETestSparse>& info = GetEnum<ETestSparse>();

	CHECK(info.FromName("High") == ETestSparse::High);
	CHECK(!info.FromName("high").HasValue());
	CHECK(!info.FromName("").HasValue());
	CHECK(info.NameOf(ETestSparse::Top) == StringView("Top"));
	CHECK(info.NameOf(static_cast<ETestSparse>(4)).IsEmpty());
	CHECK(info.Contains(ETestSparse::Low));
	CHECK(!info.Contains(static_cast<ETestSparse>(4)));
}

TEST_CASE("A signed enum keeps its negative value")
{
	const Enum<ETestSigned>& info = GetEnum<ETestSigned>();

	REQUIRE(info.Count() == 3);
	CHECK(info[0].Value == ETestSigned::Below);
	CHECK(std::to_underlying(info[0].Value) == -3);
	CHECK(info.ToString(ETestSigned::Below) == "Below");
	CHECK(info.ToString(static_cast<ETestSigned>(-1)) == "-1");

	const Result<ETestSigned, Error> parsed = info.FromString("-1");

	REQUIRE(parsed.has_value());
	CHECK(std::to_underlying(*parsed) == -1);
}

TEST_CASE("An alias is found by name but skipped by value")
{
	const Enum<ETestAlias>& info = GetEnum<ETestAlias>();

	REQUIRE(info.Count() == 4);
	CHECK(info[2].bAlias);
	CHECK(info[2].Name == StringView("Other"));
	CHECK(!info[1].bAlias);
	CHECK(info.FromName("Other") == ETestAlias::Second);
	CHECK(info.NameOf(ETestAlias::Second) == StringView("Second"));
	CHECK(!info.HasDuplicateValues());
}

TEST_CASE("A one-entry enum and a long enum declare")
{
	CHECK(GetEnum<ETestOne>()[0].Name == StringView("Only"));

	const Enum<ETestMany>& many = GetEnum<ETestMany>();

	CHECK(many[0].Name == StringView("E00"));
	CHECK(many[99].Name == StringView("E99"));
	CHECK(std::to_underlying(many[99].Value) == 99);
}

TEST_CASE("Flags get their own bits and bit operators")
{
	const Enum<ETestFlags>& info = GetEnum<ETestFlags>();

	CHECK(info.IsFlags());
	CHECK(info.Count() == 5);
	CHECK(std::to_underlying(ETestFlags::Both) == 8);

	ETestFlags value = ETestFlags::None;
	value |= ETestFlags::Fizz;
	value |= ETestFlags::Both;

	CHECK(HasAllFlags(value, ETestFlags::Fizz));
	CHECK(!HasAllFlags(value, ETestFlags::Fizz | ETestFlags::Buzz));
	CHECK(HasAnyFlag(value, ETestFlags::Fizz | ETestFlags::Buzz));
	CHECK(!HasAnyFlag(value, ETestFlags::Buzz));

	value &= ~ETestFlags::Fizz;

	CHECK(value == ETestFlags::Both);
	CHECK((value ^ ETestFlags::Both) == ETestFlags::None);
}

TEST_CASE("Flags are written by name joined with a bar")
{
	const Enum<ETestFlags>& info = GetEnum<ETestFlags>();

	CHECK(info.ToString(ETestFlags::None) == "None");
	CHECK(info.ToString(ETestFlags::Buzz) == "Buzz");
	CHECK(info.ToString(ETestFlags::Fizz | ETestFlags::Buzz) == "Fizz|Buzz");
	CHECK(info.ToString(ETestFlags::Both | ETestFlags::Fizz) == "Fizz|Both");
	CHECK(info.ToString(ETestFlags::Fizz | static_cast<ETestFlags>(0x20)) == "Fizz|0x20");
	CHECK(info.ToString(static_cast<ETestFlags>(0x20)) == "0x20");
}

TEST_CASE("Flags read back what they write")
{
	const Enum<ETestFlags>& info = GetEnum<ETestFlags>();

	for (uint32 bits = 0; bits < 64; ++bits)
	{
		const ETestFlags value = static_cast<ETestFlags>(bits);
		const Result<ETestFlags, Error> parsed = info.FromString(info.ToString(value).View());

		REQUIRE(parsed.has_value());
		CHECK(*parsed == value);
	}
}

TEST_CASE("Flags read spaces, aliases, numbers and an empty list")
{
	const Enum<ETestFlags>& info = GetEnum<ETestFlags>();

	CHECK(info.FromString(" Fizz | Buzz ").value() == (ETestFlags::Fizz | ETestFlags::Buzz));
	CHECK(info.FromString("Mixed").value() == ETestFlags::Mixed);
	CHECK(info.FromString("Both|0x1").value() == (ETestFlags::Both | ETestFlags::Fizz));
	CHECK(info.FromString("").value() == ETestFlags::None);
}

TEST_CASE("Reading a bad name or number reports the type and the term")
{
	const Enum<ETestFlags>& flags = GetEnum<ETestFlags>();
	const Result<ETestFlags, Error> bad_flag = flags.FromString("Fizz|Nope");

	REQUIRE(!bad_flag.has_value());
	CHECK(bad_flag.error().Message().Find("ETestFlags") != kInvalidIndex);
	CHECK(bad_flag.error().Message().Find("Nope") != kInvalidIndex);

	CHECK(!flags.FromString("Fizz||Buzz").has_value());
	CHECK(!GetEnum<ETestDevice>().FromString("Tablet").has_value());
	CHECK(!GetEnum<ETestDevice>().FromString("3x").has_value());
	CHECK(!GetEnum<ETestSigned>().FromString("300").has_value());
}

TEST_CASE("A plain enum is written by name or number and read back")
{
	const Enum<ETestDevice>& info = GetEnum<ETestDevice>();

	CHECK(info.ToString(ETestDevice::Laptop) == "Laptop");
	CHECK(info.ToString(static_cast<ETestDevice>(9)) == "9");
	CHECK(info.FromString("Handheld").value() == ETestDevice::Handheld);
	CHECK(info.FromString("9").value() == static_cast<ETestDevice>(9));
}

TEST_CASE("Flags over a 64-bit type keep high bits")
{
	const Enum<ETestWide>& info = GetEnum<ETestWide>();

	CHECK(std::to_underlying(ETestWide::High) == (1ull << 40));
	CHECK(info.ToString(ETestWide::High | ETestWide::Low) == "Low|High");
	CHECK(info.FromString("High").value() == ETestWide::High);
}

TEST_CASE("One formatter prints every declared enum")
{
	CHECK(std::format("{}", ETestDevice::Laptop) == "Laptop");
	CHECK(std::format("{}", static_cast<ETestDevice>(9)) == "9");
	CHECK(std::format("{}", ETestFlags::Fizz | ETestFlags::Buzz) == "Fizz|Buzz");
	CHECK(std::format("[{:>8}]", ETestDevice::Laptop) == "[  Laptop]");
}

} // namespace CR

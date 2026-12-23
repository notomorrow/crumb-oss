// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Memory/InlineAllocator.hpp>
#include <Shared/CountingAllocator.hpp>

#include <cstring>
#include <string_view>
#include <type_traits>

namespace {

using namespace CR;

using FormatTestAllocator = CountingAllocator;
using InlineFormatTestAllocator = InlineAllocator<24, FormatTestAllocator>;

template <size_t N>
struct FormatLiteral
{
	char Data[N] = {};

	constexpr FormatLiteral(const char (&text)[N])
	{
		for (size_t index = 0; index < N; ++index)
		{
			Data[index] = text[index];
		}
	}

	constexpr size_t Size() const
	{
		return N - 1;
	}
};

template <FormatLiteral Text, typename... Args>
concept FormatCompiles = requires {
	typename std::
		integral_constant<bool, (std::format_string<Args...>(std::string_view(Text.Data, Text.Size())), true)>;
};

struct AllocScope
{
	AllocScope()
	{
		CountingAllocator::Reset();
	}

	size_t LiveAllocations() const
	{
		return CountingAllocator::sAllocations - CountingAllocator::sFrees;
	}

	size_t TotalAllocations() const
	{
		return CountingAllocator::sAllocations;
	}
};

} // namespace

TEST_CASE("Format strings are checked at compile time")
{
	static_assert(FormatCompiles<"{} and {:.2f}", int, float>);
	static_assert(FormatCompiles<"{:>8}", StringView>);
	static_assert(!FormatCompiles<"{} {}", int>);
	static_assert(!FormatCompiles<"{:d}", StringView>);
	static_assert(!FormatCompiles<"{:.2f}", const char*>);
	static_assert(!FormatCompiles<"{", int>);
}

TEST_CASE("Format takes the standard specs")
{
	CHECK(Format("{:.3f}", 3.14159f) == "3.142");
	CHECK(Format("[{:>8}]", 42) == "[      42]");
	CHECK(Format("[{:<6}]", "left") == "[left  ]");
	CHECK(Format("[{:^7}]", "mid") == "[  mid  ]");
	CHECK(Format("{:#x} {:08b}", 255, 5) == "0xff 00000101");
	CHECK(Format("{:+d} {:e}", 7, 1500.0) == "+7 1.500000e+03");
	CHECK(Format("{1} {0}", "second", "first") == "first second");
	CHECK(Format("{{}}") == "{}");
	CHECK(Format("").IsEmpty());
}

TEST_CASE("Format writes String and StringView")
{
	const String name = "brush";
	const StringView shape = "wedge";

	CHECK(Format("{} {}", name, shape) == "brush wedge");
	CHECK(Format("[{:>7}|{:<7}]", name, shape) == "[  brush|wedge  ]");
	CHECK(Format("{:.3}", shape) == "wed");
}

TEST_CASE("Format allocates once at the exact size")
{
	AllocScope allocs;

	{
		const BasicString<FormatTestAllocator> text = Format<FormatTestAllocator>(
			"{} has {} planes and {} faces",
			"The north wall brush",
			6,
			6);

		CHECK(text == "The north wall brush has 6 planes and 6 faces");
		CHECK(text.Capacity() == text.Size());
		CHECK(allocs.TotalAllocations() == 1);
	}

	CHECK(allocs.LiveAllocations() == 0);
}

TEST_CASE("Short formatted text stays inline")
{
	AllocScope allocs;

	const BasicString<InlineFormatTestAllocator> text = Format<InlineFormatTestAllocator>("{}x{}", 1920, 1080);

	CHECK(text == "1920x1080");
	CHECK(allocs.TotalAllocations() == 0);
}

TEST_CASE("FormatTo appends into spare capacity without allocating")
{
	AllocScope allocs;

	{
		BasicString<FormatTestAllocator> text = "Areas:";
		text.Reserve(256);
		const size_t allocations = allocs.TotalAllocations();

		for (int area = 0; area < 10; ++area)
		{
			FormatTo(text, " {:02}", area);
		}

		CHECK(text == "Areas: 00 01 02 03 04 05 06 07 08 09");
		CHECK(allocs.TotalAllocations() == allocations);
	}

	CHECK(allocs.LiveAllocations() == 0);
}

TEST_CASE("FormatTo grows a full string")
{
	String text;

	for (int index = 0; index < 100; ++index)
	{
		FormatTo(text, "{},", index % 10);
	}

	CHECK(text.Size() == 200);
	CHECK(text.StartsWith("0,1,2,"));
	CHECK(text.EndsWith("8,9,"));
	CHECK(text.Capacity() >= text.Size());
}

TEST_CASE("FormatTo takes the string it appends to as an argument")
{
	String inline_text = "ab";
	FormatTo(inline_text, "{}{}", inline_text, inline_text);
	CHECK(inline_text == "ababab");
	CHECK(std::strlen(inline_text.CStr()) == inline_text.Size());

	String heap_text("0123456789012345678901234567890123456789");
	FormatTo(heap_text, "{}", heap_text);
	CHECK(heap_text.Size() == 80);
	CHECK(heap_text.EndsWith("0123456789012345678901234567890123456789"));

	String view_text("abcdefghijabcdefghijabcdefghij");
	FormatTo(view_text, "-{}", view_text.View());
	CHECK(view_text == "abcdefghijabcdefghijabcdefghij-abcdefghijabcdefghijabcdefghij");

	String spare("x");
	spare.Reserve(64);
	FormatTo(spare, "{}{}", spare, spare.View());
	CHECK(spare == "xxx");
}

TEST_CASE("FormatInto writes what fits and returns the size of the whole text")
{
	char buffer[8];
	const int32 number = 12345;

	CHECK(FormatInto(buffer, sizeof(buffer), "{}", std::make_format_args(number)) == 5);
	CHECK(StringView(buffer, 5) == StringView("12345"));

	Memory::Fill(buffer, uint8('x'), sizeof(buffer));
	CHECK(FormatInto(buffer, 4, "n={}!", std::make_format_args(number)) == 8);
	CHECK(StringView(buffer, 4) == StringView("n=12"));
	CHECK(StringView(buffer + 4, 4) == StringView("xxxx"));
}

TEST_CASE("FormatIntoBuffer returns the written view and truncates to the buffer size")
{
	char small[6];
	CHECK(FormatIntoBuffer(small, "{}={}", "k", 42) == StringView("k=42"));
	CHECK(FormatIntoBuffer(small, "abcdef") == StringView("abcdef"));
	CHECK(FormatIntoBuffer(small, "abcdefghi") == StringView("abcdef"));
	CHECK(FormatIntoBuffer(small, "") == StringView(""));
}

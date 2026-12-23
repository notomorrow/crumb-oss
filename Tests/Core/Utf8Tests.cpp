// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Utf8.hpp>

#include <doctest/doctest.h>

using namespace CR;

TEST_CASE("ReadUtf8CodePoint reads each sequence length and stops at the end of the text")
{
	const StringView text("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
	size_t index = 0;
	uint32 code_point = 0;

	REQUIRE(ReadUtf8CodePoint(text, index, code_point));
	CHECK(code_point == 'a');
	REQUIRE(ReadUtf8CodePoint(text, index, code_point));
	CHECK(code_point == 0xE9);
	REQUIRE(ReadUtf8CodePoint(text, index, code_point));
	CHECK(code_point == 0x20AC);
	REQUIRE(ReadUtf8CodePoint(text, index, code_point));
	CHECK(code_point == 0x1F600);
	CHECK(index == text.Size());

	CHECK_FALSE(ReadUtf8CodePoint(text, index, code_point));
	CHECK(index == text.Size());

	size_t past_end = text.Size() + 3;
	CHECK_FALSE(ReadUtf8CodePoint(text, past_end, code_point));
	CHECK(past_end == text.Size() + 3);

	size_t start = 0;
	CHECK_FALSE(ReadUtf8CodePoint(StringView(), start, code_point));
	CHECK(start == 0);
}

TEST_CASE("ReadUtf8CodePoint leaves the index alone for a sequence cut short at the end")
{
	const StringView text("a\xE2\x82");
	size_t index = 1;
	uint32 code_point = 0;

	CHECK_FALSE(ReadUtf8CodePoint(text, index, code_point));
	CHECK(index == 1);
}

TEST_CASE("AppendUtf8CodePoint writes each sequence length and refuses surrogates and values past U+10FFFF")
{
	String text;

	CHECK(AppendUtf8CodePoint('a', text));
	CHECK(AppendUtf8CodePoint(0xE9, text));
	CHECK(AppendUtf8CodePoint(0x20AC, text));
	CHECK(AppendUtf8CodePoint(0x10FFFF, text));
	CHECK(text == StringView("a\xC3\xA9\xE2\x82\xAC\xF4\x8F\xBF\xBF"));

	String refused;

	CHECK_FALSE(AppendUtf8CodePoint(0xD800, refused));
	CHECK_FALSE(AppendUtf8CodePoint(0xDFFF, refused));
	CHECK_FALSE(AppendUtf8CodePoint(0x110000, refused));
	CHECK_FALSE(AppendUtf8CodePoint(0xFFFFFFFF, refused));
	CHECK(refused.IsEmpty());
}

TEST_CASE("IsValidUtf8 refuses overlong forms, surrogates, stray bytes and values past U+10FFFF")
{
	CHECK(IsValidUtf8(StringView()));
	CHECK(IsValidUtf8(StringView("plain")));
	CHECK(IsValidUtf8(StringView("\xC3\xA9")));
	CHECK(IsValidUtf8(StringView("\xE2\x82\xAC")));
	CHECK(IsValidUtf8(StringView("\xF0\x9F\x98\x80")));

	CHECK_FALSE(IsValidUtf8(StringView("\xC3")));
	CHECK_FALSE(IsValidUtf8(StringView("\xC3\x28")));
	CHECK_FALSE(IsValidUtf8(StringView("\x80")));
	CHECK_FALSE(IsValidUtf8(StringView("\xC0\xAF")));
	CHECK_FALSE(IsValidUtf8(StringView("\xED\xA0\x80")));
	CHECK_FALSE(IsValidUtf8(StringView("\xF4\x90\x80\x80")));
}

TEST_CASE("HasNullCharacter finds a null anywhere in the text")
{
	CHECK_FALSE(HasNullCharacter(StringView("abc")));
	CHECK_FALSE(HasNullCharacter(StringView()));
	CHECK(HasNullCharacter(StringView("a\0b", 3)));
	CHECK(HasNullCharacter(StringView("ab\0", 3)));
}

TEST_CASE("TruncateUtf8 cuts at a whole character")
{
	CHECK(TruncateUtf8(StringView("abc"), 10) == StringView("abc"));
	CHECK(TruncateUtf8(StringView("abcdef"), 3) == StringView("abc"));
	CHECK(TruncateUtf8(StringView("ab\xC3\xA9"), 3) == StringView("ab"));
	CHECK(TruncateUtf8(StringView("ab\xC3\xA9"), 4) == StringView("ab\xC3\xA9"));
	CHECK(TruncateUtf8(StringView("\xF0\x90\x90\x80x"), 2).IsEmpty());
	CHECK(TruncateUtf8(StringView("abcdefghijklm\xC3\xA9xyz"), 14) == StringView("abcdefghijklm"));
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Memory/Memory.hpp>
#include <Shared/CountingAllocator.hpp>

#include <cstring>

namespace {

using namespace CR;

bool IsInsideObject(const String& string)
{
	const std::byte* data = reinterpret_cast<const std::byte*>(string.Data());
	const std::byte* object = reinterpret_cast<const std::byte*>(&string);

	return data >= object && data < object + sizeof(string);
}

} // namespace

TEST_CASE("StringView searches and slices text")
{
	constexpr StringView text = "pending change";

	static_assert(text.Size() == 14);
	static_assert(text.StartsWith("pend"));
	static_assert(text.Find("change") == 8);
	static_assert(text.Find("dragon") == kInvalidIndex);

	CHECK(text.Substring(8) == "change");
	CHECK(text.Substring(0, 7) == "pending");
	CHECK(text.Substring(8, 100) == "change");
	CHECK(text.FindLast("e") == 13);
	CHECK(text.EndsWith("ange"));
	CHECK(text.Contains("g c"));
	CHECK(StringView() == "");
	CHECK(StringView("ab") < StringView("b"));
	CHECK(StringView("h\xC3\xA9llo").CountCodePoints() == 5);
}

static_assert(StringView("abcabc").Find("bc") == 1, "Find works in constant expressions");
static_assert(StringView("abcabc").Find("bc", 2) == 4, "Find starts at its start position");
static_assert(StringView("abcabc").FindLast("bc") == 4, "FindLast works in constant expressions");
static_assert(StringView("abcabc").StartsWith("abc"), "StartsWith works in constant expressions");
static_assert(StringView("abcabc").EndsWith("cabc"), "EndsWith works in constant expressions");
static_assert(StringView("abc") == StringView("abc"), "Equality works in constant expressions");
static_assert(StringView("abc") < StringView("abd"), "Ordering works in constant expressions");
static_assert(StringView("ab") < StringView("abc"), "A prefix orders first");
static_assert(CStringLength("pending") == 7, "CStringLength works in constant expressions");

TEST_CASE("StringView handles empty text, long needles and matches at both ends")
{
	const StringView text = "needle in a haystack needle";
	const StringView empty;

	CHECK(text.Find("needle") == 0);
	CHECK(text.FindLast("needle") == 21);
	CHECK(text.Find("needle", 1) == 21);
	CHECK(text.Find("needle", 22) == kInvalidIndex);
	CHECK(text.Find("e", text.Size()) == kInvalidIndex);
	CHECK(text.Find("", 5) == 5);
	CHECK(text.Find("", text.Size()) == text.Size());
	CHECK(text.Find("", text.Size() + 1) == kInvalidIndex);
	CHECK(text.FindLast("") == text.Size());
	CHECK(text.Find("needle in a haystack needle!") == kInvalidIndex);
	CHECK(text.FindLast("needle in a haystack needle!") == kInvalidIndex);
	CHECK(text.StartsWith(text));
	CHECK(text.EndsWith(text));
	CHECK_FALSE(StringView("needle").StartsWith("needles"));
	CHECK_FALSE(StringView("needle").EndsWith("a needle"));

	CHECK(empty.Find("") == 0);
	CHECK(empty.Find("a") == kInvalidIndex);
	CHECK(empty.FindLast("a") == kInvalidIndex);
	CHECK(empty.StartsWith(""));
	CHECK(empty.EndsWith(""));
	CHECK_FALSE(empty.StartsWith("a"));
	CHECK(empty == StringView(""));
	CHECK(empty == StringView(nullptr));
	CHECK(empty < StringView("a"));
	CHECK((empty <=> StringView()) == std::strong_ordering::equal);
}

TEST_CASE("StringView orders bytes as unsigned values")
{
	CHECK(StringView("a") < StringView("\xC3\xA9"));
	CHECK(StringView("\x7F") < StringView("\x80"));
	CHECK(StringView("abc\xFF") > StringView("abc\x01"));
	CHECK((StringView("abc") <=> StringView("abc")) == std::strong_ordering::equal);
	CHECK(StringView("abc") != StringView("abd"));
	CHECK(StringView("abc") != StringView("ab"));
}

TEST_CASE("String keeps short text inline and spills long text to the heap")
{
	String text = "short";
	CHECK(text.Size() == 5);
	CHECK(std::strcmp(text.CStr(), "short") == 0);
	CHECK(IsInsideObject(text));

	text.Append(" and now a good deal longer than inline");
	CHECK_FALSE(IsInsideObject(text));
	CHECK(text == "short and now a good deal longer than inline");
	CHECK(text.CStr()[text.Size()] == '\0');

	String empty;
	CHECK(empty.IsEmpty());
	CHECK(empty.Size() == 0);
	CHECK(std::strcmp(empty.CStr(), "") == 0);
}

TEST_CASE("String appends, inserts, erases and resizes")
{
	String text = "hello";
	text += ", world";
	text += '!';
	CHECK(text == "hello, world!");

	text.Insert(5, " there");
	CHECK(text == "hello there, world!");

	text.Erase(5, 6);
	CHECK(text == "hello, world!");

	text.Erase(5);
	CHECK(text == "hello");

	text.Resize(8, '.');
	CHECK(text == "hello...");

	text.Resize(2);
	CHECK(text == "he");

	text.Resize(0);
	CHECK(text.IsEmpty());

	const String joined = String("a") + "b" + StringView("c");
	CHECK(joined == "abc");
}

TEST_CASE("String handles text taken from itself")
{
	String text = "abc";
	text.Append(text.View());
	CHECK(text == "abcabc");

	text.Insert(1, text.Substring(3, 2));
	CHECK(text == "aabbcabc");

	text = text.Substring(2, 3);
	CHECK(text == "bbc");

	String long_text = "0123456789012345678901234567890123456789";
	long_text.Append(long_text.View());
	CHECK(long_text.Size() == 80);
	CHECK(long_text.Substring(40) == "0123456789012345678901234567890123456789");
}

TEST_CASE("String searches and compares like its view")
{
	const String text = "path/to/file.cdf";

	CHECK(text.Find("/") == 4);
	CHECK(text.FindLast("/") == 7);
	CHECK(text.EndsWith(".cdf"));
	CHECK(text.StartsWith("path"));
	CHECK(text.Substring(8) == "file.cdf");
	CHECK(text < StringView("zzz"));
	CHECK(text == String("path/to/file.cdf"));
	CHECK(text.GetHash() == StringView("path/to/file.cdf").GetHash());
}

TEST_CASE("String keys are found by StringView in a Map")
{
	HashMap<String, int> map;
	map.Set("alpha", 1);
	map.Set(String("beta"), 2);

	CHECK(map.Find(StringView("alpha"))->Value == 1);
	CHECK(map.At(StringView("beta")) == 2);
	CHECK(map.Find(StringView("gamma")) == map.end());
}

TEST_CASE("String grows once for long text and geometrically when built a piece at a time")
{
	const String long_text("0123456789012345678901234567890123456789012345678901234567890123");
	CHECK(long_text.Size() == 64);
	CHECK(long_text.Capacity() == 64);

	String built;
	const char* previous = built.Data();
	int moves = 0;

	for (int index = 0; index < 1000; ++index)
	{
		built.Insert(0, "x");

		if (built.Data() != previous)
		{
			previous = built.Data();
			++moves;
		}
	}

	CHECK(built.Size() == 1000);
	CHECK(moves <= 12);
}

TEST_CASE("String keeps its buffer terminated after it is emptied")
{
	String inline_text = "abc";
	inline_text.Clear();
	CHECK(std::strlen(inline_text.Data()) == 0);

	String heap_text("this text is long enough to live on the heap");
	heap_text.Erase(0);
	CHECK(std::strlen(heap_text.Data()) == 0);

	heap_text = "more text that is also long enough for the heap";
	heap_text.Resize(0);
	CHECK(std::strlen(heap_text.Data()) == 0);
	CHECK(heap_text.IsEmpty());
	CHECK(heap_text.CStr()[0] == '\0');
}

TEST_CASE("String appends into spare capacity without allocating")
{
	CountingAllocator::Reset();

	{
		BasicString<CountingAllocator> text;
		text.Reserve(100);
		const size_t allocations = CountingAllocator::sAllocations;

		for (int index = 0; index < 100; ++index)
		{
			text.PushBack('x');
		}

		CHECK(text.Size() == 100);
		CHECK(CountingAllocator::sAllocations == allocations);

		char* written = text.AppendUninitialized(3);
		Memory::Copy(written, "end", 3);
		CHECK(text.EndsWith("end"));
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("Trimmed drops spaces, tabs and line breaks at both ends and nothing inside")
{
	CHECK(StringView("  a b \t\r\n").Trimmed() == StringView("a b"));
	CHECK(StringView("a").Trimmed() == StringView("a"));
	CHECK(StringView("  \t ").Trimmed().IsEmpty());
	CHECK(StringView().Trimmed().IsEmpty());
	CHECK(String("\n x \n").Trimmed() == StringView("x"));
}

TEST_CASE("CharAt counts characters rather than bytes in multi-byte text")
{
	const StringView text("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80z");
	const String owned(text);

	CHECK(text.Size() == 11);
	CHECK(text.CharAt(0) == 'a');
	CHECK(text.CharAt(1) == 0xE9);
	CHECK(text.CharAt(2) == 0x20AC);
	CHECK(text.CharAt(3) == 0x1F600);
	CHECK(text.CharAt(4) == 'z');
	CHECK(text.CharAt(5) == kInvalidCodePoint);
	CHECK(text.CharAt(100) == kInvalidCodePoint);

	for (size_t index = 0; index < 6; ++index)
	{
		CHECK(owned.CharAt(index) == text.CharAt(index));
	}

	CHECK(StringView().CharAt(0) == kInvalidCodePoint);
}

TEST_CASE("CharAt returns kInvalidCodePoint for a character that isn't valid UTF-8")
{
	const StringView cut("a\xE2\x82", 3);
	const StringView overlong("\xC0\x80"
	                          "b",
	                          3);

	CHECK(cut.CharAt(0) == 'a');
	CHECK(cut.CharAt(1) == kInvalidCodePoint);
	CHECK(overlong.CharAt(0) == kInvalidCodePoint);
	CHECK(overlong.CharAt(1) == 'b');
}

TEST_CASE("CharAt reads past a null character, since a view knows its size")
{
	const StringView text("a\0\xC3\xA9", 4);

	CHECK(text.CharAt(1) == 0);
	CHECK(text.CharAt(2) == 0xE9);
}

TEST_CASE("GetEditDistanceIgnoreAsciiCase counts single-byte edits and ignores case")
{
	CHECK(GetEditDistanceIgnoreAsciiCase("", "") == 0);
	CHECK(GetEditDistanceIgnoreAsciiCase("Entity", "entity") == 0);
	CHECK(GetEditDistanceIgnoreAsciiCase("kitten", "sitting") == 3);
	CHECK(GetEditDistanceIgnoreAsciiCase("", "abc") == 3);
	CHECK(GetEditDistanceIgnoreAsciiCase("PointLight", "PointLigth") == 2);
}

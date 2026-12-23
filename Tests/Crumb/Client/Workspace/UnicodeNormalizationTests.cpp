// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Client/Workspace/UnicodeNormalization.hpp>

using namespace CR;

TEST_CASE("NormalizeToNfc: composes decomposed names and leaves composed ones")
{
	struct Case
	{
		const char* Input;
		const char* Expected;
	};

	const Case cases[] = {
		{"Plain/Ascii.txt", "Plain/Ascii.txt"},
		{"Cafe\xCC\x81.txt", "Caf\xC3\xA9.txt"},
		{"Caf\xC3\xA9.txt", "Caf\xC3\xA9.txt"},
		{"a\xCC\xA3\xCC\x82", "\xE1\xBA\xAD"},
		{"a\xCC\x82\xCC\xA3", "\xE1\xBA\xAD"},
		{"\xE1\x84\x80\xE1\x85\xA1\xE1\x86\xA8", "\xEA\xB0\x81"},
		{"\xE1\x84\x80\xE1\x85\xA1", "\xEA\xB0\x80"},
		{"\xE2\x84\xAB", "\xC3\x85"},
		{"\xE0\xA4\x95\xE0\xA4\xBC", "\xE0\xA4\x95\xE0\xA4\xBC"},
		{"\xE0\xA5\x98", "\xE0\xA4\x95\xE0\xA4\xBC"},
		{"\xCC\x81"
		 "e",
		 "\xCC\x81"
		 "e"},
		{"\xD0\x98\xCC\x86", "\xD0\x99"},
		{"o\xCC\x88\xCC\x81", "\xC3\xB6\xCC\x81"},
		{"bad\xFF", "bad\xFF"},
	};

	for (const Case& test : cases)
	{
		CAPTURE(test.Input);
		CHECK(NormalizeToNfc(test.Input) == test.Expected);
	}

	CHECK(IsAsciiText("Source/Main.cpp"));
	CHECK_FALSE(IsAsciiText("Caf\xC3\xA9"));
}

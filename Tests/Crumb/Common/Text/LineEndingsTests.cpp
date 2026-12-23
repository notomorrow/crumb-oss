// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Text/LineEndings.hpp>

using namespace CR;

TEST_CASE("NormalizeLineEndings turns CR LF into LF and keeps a lone CR")
{
	CHECK(NormalizeLineEndings("") == "");
	CHECK(NormalizeLineEndings("no newline") == "no newline");
	CHECK(NormalizeLineEndings("a\r\nb\r\n") == "a\nb\n");
	CHECK(NormalizeLineEndings("a\r\nb") == "a\nb");
	CHECK(NormalizeLineEndings("a\rb\r") == "a\rb\r");
	CHECK(NormalizeLineEndings("a\r\r\nb") == "a\r\nb");
	CHECK(NormalizeLineEndings("mixed\nand\r\nmore\n") == "mixed\nand\nmore\n");
	CHECK(NormalizeLineEndings("\r\n\r\n") == "\n\n");
}

TEST_CASE("NormalizeLineEndingsInPlace matches NormalizeLineEndings")
{
	for (const StringView text : {StringView(""), StringView("a\r\nb\r\n"), StringView("a\rb\r\r\nc\r"), StringView("\r\n"), StringView("plain\n")})
	{
		String in_place(text);
		NormalizeLineEndingsInPlace(in_place);
		CHECK(in_place == NormalizeLineEndings(text));
	}
}

TEST_CASE("ConvertLineEndings writes LF as the target and keeps a final line with no newline")
{
	CHECK(ConvertLineEndings("a\nb\n", ELineEndings::LF) == "a\nb\n");
	CHECK(ConvertLineEndings("a\nb\n", ELineEndings::CRLF) == "a\r\nb\r\n");
	CHECK(ConvertLineEndings("a\nb", ELineEndings::CRLF) == "a\r\nb");
	CHECK(ConvertLineEndings("", ELineEndings::CRLF) == "");
	CHECK(ConvertLineEndings("\n", ELineEndings::CRLF) == "\r\n");
	CHECK(ConvertLineEndings("a\rb\n", ELineEndings::CRLF) == "a\rb\r\n");
}

TEST_CASE("ConvertLineEndings resolves Native to the platform's line ending")
{
#if CR_PLATFORM_WINDOWS
	CHECK(ResolveLineEndings(ELineEndings::Native) == ELineEndings::CRLF);
	CHECK(ConvertLineEndings("a\n", ELineEndings::Native) == "a\r\n");
#else
	CHECK(ResolveLineEndings(ELineEndings::Native) == ELineEndings::LF);
	CHECK(ConvertLineEndings("a\n", ELineEndings::Native) == "a\n");
#endif
	CHECK(GetLineEndingText(ELineEndings::CRLF) == "\r\n");
	CHECK(GetLineEndingText(ELineEndings::LF) == "\n");
}

TEST_CASE("Line endings round trip exactly for files written in one style")
{
	const StringView crlf_files[] = {"", "a\r\n", "a\r\nb", "a\r\n\r\nb\r\n", "x\ry\r\n", "x\r\r\ny\r\n", "end\r"};

	for (const StringView text : crlf_files)
	{
		CHECK(ConvertLineEndings(NormalizeLineEndings(text), ELineEndings::CRLF) == text);
	}

	const StringView lf_files[] = {"", "a\n", "a\nb", "a\n\nb\n", "x\ry\n", "end\r"};

	for (const StringView text : lf_files)
	{
		CHECK_FALSE(HasCrLf(text));
		CHECK(ConvertLineEndings(NormalizeLineEndings(text), ELineEndings::LF) == text);
	}

	CHECK(HasCrLf("a\r\n"));
	CHECK_FALSE(HasCrLf("a\r"));
}

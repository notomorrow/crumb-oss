// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Text/TextContent.hpp>

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>

using namespace CR;

namespace {

ConstByteView AsBytes(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}

} // namespace

TEST_CASE("IsTextContent accepts ASCII, multi-byte UTF-8 and an empty file")
{
	CHECK(IsTextContent(AsBytes("")));
	CHECK(IsTextContent(AsBytes("plain ascii\nwith lines\r\n")));
	CHECK(IsTextContent(AsBytes("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80 and a long ASCII run after it")));
}

TEST_CASE("IsTextContent refuses malformed UTF-8 anywhere in the bytes")
{
	CHECK_FALSE(IsTextContent(AsBytes("bad \xFF byte")));
	CHECK_FALSE(IsTextContent(AsBytes("overlong \xC0\xAF slash")));
	CHECK_FALSE(IsTextContent(AsBytes("surrogate \xED\xA0\x80 here")));
	CHECK_FALSE(IsTextContent(AsBytes("lone continuation \x80")));

	String late;
	late.Resize(200000, 'a');
	late.Append("\xFE");
	CHECK_FALSE(IsTextContent(AsBytes(late)));
}

TEST_CASE("IsTextContent refuses a NUL byte only in the first 64 KiB")
{
	CHECK_FALSE(IsTextContent(AsBytes(StringView("ab\0cd", 5))));

	String early;
	early.Resize(kTextNullScanSize - 1, 'a');
	early.Append(StringView("\0", 1));
	CHECK_FALSE(IsTextContent(AsBytes(early)));

	String late;
	late.Resize(kTextNullScanSize, 'a');
	late.Append(StringView("\0", 1));
	CHECK(IsTextContent(AsBytes(late)));
}

TEST_CASE("IsTextContent on a prefix accepts a UTF-8 sequence cut at the end only when it could be completed")
{
	const StringView euro("ab\xE2\x82\xAC");

	CHECK_FALSE(IsTextContent(AsBytes(euro.Substring(0, 4))));
	CHECK(IsTextContent(AsBytes(euro.Substring(0, 4)), true));
	CHECK(IsTextContent(AsBytes(euro.Substring(0, 3)), true));
	CHECK(IsTextContent(AsBytes(StringView("ab\xF0\x9F\x98")), true));
	CHECK(IsTextContent(AsBytes(StringView("ab\xF0")), true));

	CHECK_FALSE(IsTextContent(AsBytes(StringView("ab\xED\xA0")), true));
	CHECK_FALSE(IsTextContent(AsBytes(StringView("ab\xE0\x80")), true));
	CHECK_FALSE(IsTextContent(AsBytes(StringView("ab\xF4\x90")), true));
	CHECK_FALSE(IsTextContent(AsBytes(StringView("ab\xFF")), true));
	CHECK_FALSE(IsTextContent(AsBytes(StringView("\xE2\x82x")), true));
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashMap.hpp>
#include <Core/Format.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include "ContentTestData.hpp"

using namespace CR;

namespace {

ContentHash ParseOrZero(StringView text)
{
	return ContentHash::TryParse(text).GetOr(ContentHash{});
}

} // namespace

TEST_CASE("Content hashes match the BLAKE3 test vectors")
{
	struct Vector
	{
		size_t Size;
		const char* pHash;
	};

	const Vector vectors[] = {
		{0, "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262"},
		{1, "2d3adedff11b61f14c886e35afa036736dcd87a74d27b5c1510225d0f592e213"},
		{1023, "10108970eeda3eb932baac1428c7a2163b0e924c9a9e25b35bba72b28f70bd11"},
		{1024, "42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7"},
		{1025, "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444"},
	};

	for (const Vector& vector : vectors)
	{
		const ByteBuffer input = MakeVectorInput(vector.Size);
		CAPTURE(vector.Size);
		CHECK(HashContent(input.ToByteView()).ToString() == vector.pHash);
	}

	const char text[] = "abc";
	CHECK(
		HashContent(ConstByteView(reinterpret_cast<const std::byte*>(text), 3)).ToString() ==
		"6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85");
}

TEST_CASE("Hashing content in pieces gives the same hash as hashing it whole")
{
	const ByteBuffer input = MakeRandomBytes(100000, 7);
	const ConstByteView bytes = input.ToByteView();
	ContentHasher hasher;
	size_t offset = 0;
	size_t piece = 1;

	while (offset < bytes.Size())
	{
		const size_t count = piece < bytes.Size() - offset ? piece : bytes.Size() - offset;
		hasher.Update(bytes.Slice(offset, count));
		offset += count;
		piece = piece * 3 + 1;
	}

	CHECK(hasher.Finish() == HashContent(bytes));

	const ContentHasher copy = hasher;
	hasher.Reset();
	CHECK(hasher.Finish() == HashContent({}));
	CHECK(copy.Finish() == HashContent(bytes));
}

TEST_CASE("A content hash's text form round trips and rejects anything that isn't 64 hex characters")
{
	const ContentHash hash = HashContent(MakeRandomBytes(64, 1).ToByteView());
	const String text = hash.ToString();

	CHECK(text.Size() == 64);
	CHECK(ParseOrZero(text) == hash);
	CHECK(Format("{}", hash) == text);

	String upper;

	for (const char character : text.View())
	{
		upper += character >= 'a' && character <= 'f' ? static_cast<char>(character - 'a' + 'A') : character;
	}

	CHECK(ParseOrZero(upper) == hash);
	CHECK_FALSE(ContentHash::TryParse(text.View().Substring(0, 63)).HasValue());
	CHECK_FALSE(ContentHash::TryParse("").HasValue());

	String bad = text;
	bad += "0";
	CHECK_FALSE(ContentHash::TryParse(bad).HasValue());

	String not_hex = text;
	not_hex[10] = 'g';
	CHECK_FALSE(ContentHash::TryParse(not_hex).HasValue());
}

TEST_CASE("Content hashes compare, order and hash by their bytes")
{
	ContentHash zero;
	CHECK(zero.IsZero());
	CHECK(zero.ToString() == "0000000000000000000000000000000000000000000000000000000000000000");

	ContentHash low;
	low.Bytes[31] = 1;
	ContentHash high;
	high.Bytes[0] = 1;

	CHECK_FALSE(low.IsZero());
	CHECK(zero < low);
	CHECK(low < high);
	CHECK_FALSE(high < low);
	CHECK(low != high);
	CHECK(low.ToString() < high.ToString());

	HashMap<ContentHash, int32> map;
	map.Insert(low, 1);
	map.Insert(high, 2);
	CHECK(map.Size() == 2);
	REQUIRE(map.Find(high) != map.end());
	CHECK(map[high] == 2);
	CHECK(map[low] == 1);
}

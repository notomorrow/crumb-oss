// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/IO/Zstd.hpp>

#include <cstddef>

using namespace CR;

TEST_CASE("Zstd round-trips bytes and refuses a frame that doesn't fit")
{
	Array<std::byte> original;

	for (int32 index = 0; index < 4096; ++index)
	{
		original.PushBack(static_cast<std::byte>(index % 7));
	}

	const ConstByteView original_view(original.Data(), original.Size());
	Result<ByteBuffer> compressed = CompressZstd(original_view, 3);
	REQUIRE(compressed.has_value());
	CHECK(compressed->Size() < original.Size());

	Array<std::byte> decoded;
	decoded.Resize(original.Size());
	Result<size_t> decoded_size = DecompressZstd(compressed->ToByteView(), ByteView(decoded.Data(), decoded.Size()));
	REQUIRE(decoded_size.has_value());
	CHECK(*decoded_size == original.Size());
	CHECK(decoded == original);

	std::byte small[16] = {};
	CHECK_FALSE(DecompressZstd(compressed->ToByteView(), ByteView(small, sizeof(small))).has_value());
}

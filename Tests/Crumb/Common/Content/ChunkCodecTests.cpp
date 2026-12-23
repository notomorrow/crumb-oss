// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/Zstd.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include "ContentTestData.hpp"

#include <Shared/SameBytes.hpp>

using namespace CR;

namespace {

ByteBuffer MakeCompressibleBytes(size_t size)
{
	ByteBuffer bytes(size, false);
	const char text[] = "Crumb keeps large binary files in chunks. ";

	for (size_t index = 0; index < size; ++index)
	{
		bytes.Data()[index] = static_cast<std::byte>(text[index % (sizeof(text) - 1)]);
	}

	return bytes;
}

} // namespace

TEST_CASE("A compressible chunk is stored with zstd and decodes back to its bytes")
{
	const ByteBuffer bytes = MakeCompressibleBytes(1 * kMiB);
	const ContentHash hash = HashContent(bytes.ToByteView());

	Result<EncodedChunk> encoded = EncodeChunk(bytes.ToByteView());
	REQUIRE(encoded.has_value());
	CHECK(encoded->Codec == EChunkCodec::Zstd);
	CHECK(encoded->Bytes.Size() < bytes.Size() / 10);

	Result<ByteBuffer> decoded =
		DecodeChunk(encoded->Codec, encoded->Bytes.ToByteView(), static_cast<uint32>(bytes.Size()), hash);
	REQUIRE(decoded.has_value());
	CHECK(SameBytes(decoded->ToByteView(), bytes.ToByteView()));
}

TEST_CASE("An incompressible chunk is stored raw and decodes back to its bytes")
{
	const ByteBuffer bytes = MakeRandomBytes(1 * kMiB, 5);
	const ContentHash hash = HashContent(bytes.ToByteView());

	Result<EncodedChunk> encoded = EncodeChunk(bytes.ToByteView());
	REQUIRE(encoded.has_value());
	CHECK(encoded->Codec == EChunkCodec::None);
	CHECK(SameBytes(encoded->Bytes.ToByteView(), bytes.ToByteView()));

	Result<ByteBuffer> decoded =
		DecodeChunk(encoded->Codec, encoded->Bytes.ToByteView(), static_cast<uint32>(bytes.Size()), hash);
	REQUIRE(decoded.has_value());
	CHECK(SameBytes(decoded->ToByteView(), bytes.ToByteView()));

	Result<EncodedChunk> empty = EncodeChunk({});
	REQUIRE(empty.has_value());
	CHECK(empty->Codec == EChunkCodec::None);
	CHECK(DecodeChunk(EChunkCodec::None, {}, 0, HashContent({})).has_value());
}

TEST_CASE("A chunk that saves under 5 percent is stored raw")
{
	ByteBuffer bytes = MakeRandomBytes(256 * kKiB, 6);
	const ByteBuffer repeated = MakeCompressibleBytes(8 * kKiB);
	bytes.Write(repeated.Size(), 0, repeated.Data());

	Result<EncodedChunk> encoded = EncodeChunk(bytes.ToByteView());
	REQUIRE(encoded.has_value());
	CHECK(encoded->Codec == EChunkCodec::None);
}

TEST_CASE("Decoding refuses a chunk with the wrong size, hash or bytes")
{
	const ByteBuffer bytes = MakeCompressibleBytes(64 * kKiB);
	const ContentHash hash = HashContent(bytes.ToByteView());
	const uint32 size = static_cast<uint32>(bytes.Size());

	Result<EncodedChunk> encoded = EncodeChunk(bytes.ToByteView());
	REQUIRE(encoded.has_value());
	REQUIRE(encoded->Codec == EChunkCodec::Zstd);
	const ConstByteView stored = encoded->Bytes.ToByteView();

	ContentHash wrong_hash = hash;
	wrong_hash.Bytes[0] ^= 1;

	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, stored, size, wrong_hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, stored, size - 1, hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, stored, size + 1, hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, stored.First(stored.Size() / 2), size, hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::None, stored, size, hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::None, bytes.ToByteView(), size - 1, hash).has_value());
	CHECK_FALSE(DecodeChunk(static_cast<EChunkCodec>(7), stored, size, hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, stored.First(4), 64 * kMiB, hash).has_value());

	ByteBuffer flipped(stored);
	flipped.Data()[flipped.Size() / 2] ^= std::byte{0x55};
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, flipped.ToByteView(), size, hash).has_value());
}

TEST_CASE("A zstd chunk must hold a real frame, and an empty chunk is only ever raw")
{
	const ContentHash empty_hash = HashContent({});

	Result<EncodedChunk> empty = EncodeChunk({});
	REQUIRE(empty.has_value());
	CHECK(empty->Codec == EChunkCodec::None);
	CHECK(empty->Bytes.Size() == 0);

	CHECK(DecodeChunk(EChunkCodec::None, {}, 0, empty_hash).has_value());
	CHECK(VerifyChunk(EChunkCodec::None, {}, 0, empty_hash).has_value());
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, {}, 0, empty_hash).has_value());
	CHECK_FALSE(VerifyChunk(EChunkCodec::Zstd, {}, 0, empty_hash).has_value());

	Result<ByteBuffer> empty_frame = CompressZstd({}, kChunkZstdLevel);
	REQUIRE(empty_frame.has_value());
	REQUIRE(empty_frame->Size() != 0);
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, empty_frame->ToByteView(), 0, empty_hash).has_value());

	const ByteBuffer bytes = MakeCompressibleBytes(4 * kKiB);
	const ContentHash hash = HashContent(bytes.ToByteView());
	CHECK_FALSE(DecodeChunk(EChunkCodec::Zstd, {}, static_cast<uint32>(bytes.Size()), hash).has_value());
}

TEST_CASE("VerifyChunk accepts what DecodeChunk accepts and refuses what it refuses")
{
	const ByteBuffer compressible = MakeCompressibleBytes(64 * kKiB);
	const ByteBuffer random = MakeRandomBytes(64 * kKiB, 8);

	for (const ByteBuffer* bytes : {&compressible, &random})
	{
		const ContentHash hash = HashContent(bytes->ToByteView());
		const uint32 size = static_cast<uint32>(bytes->Size());

		Result<EncodedChunk> encoded = EncodeChunk(bytes->ToByteView());
		REQUIRE(encoded.has_value());
		const ConstByteView stored = encoded->Bytes.ToByteView();

		ContentHash wrong_hash = hash;
		wrong_hash.Bytes[31] ^= 1;

		CHECK(VerifyChunk(encoded->Codec, stored, size, hash).has_value());
		CHECK_FALSE(VerifyChunk(encoded->Codec, stored, size, wrong_hash).has_value());
		CHECK_FALSE(VerifyChunk(encoded->Codec, stored, size + 1, hash).has_value());
		CHECK_FALSE(VerifyChunk(encoded->Codec, stored.First(stored.Size() - 1), size, hash).has_value());
		CHECK_FALSE(VerifyChunk(static_cast<EChunkCodec>(7), stored, size, hash).has_value());

		ByteBuffer flipped(stored);
		flipped.Data()[flipped.Size() / 2] ^= std::byte{0x55};
		CHECK_FALSE(VerifyChunk(encoded->Codec, flipped.ToByteView(), size, hash).has_value());
	}
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Content/ContentTestData.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {





struct TestChunk
{
	ByteBuffer Bytes;
	ContentHash Hash;
	EncodedChunk Encoded;
};


inline ByteBuffer MakeHalfCompressibleBytes(size_t size, uint64 seed)
{
	ByteBuffer bytes = MakeRandomBytes(size, seed);

	for (size_t offset = 32; offset < size; offset += 64)
	{
		bytes.Fill(size - offset < 32 ? size - offset : 32, offset, std::byte{0});
	}

	return bytes;
}


inline TestChunk MakeTestChunk(ByteBuffer bytes)
{
	TestChunk chunk;
	chunk.Hash = HashContent(bytes.ToByteView());
	Result<EncodedChunk> encoded = EncodeChunk(bytes.ToByteView());

	if (encoded.has_value())
	{
		chunk.Encoded = std::move(*encoded);
	}

	chunk.Bytes = std::move(bytes);

	return chunk;
}


inline Result<bool> PutTestChunk(ChunkStore& store, const TestChunk& chunk)
{
	return store.Put(
		chunk.Hash,
		chunk.Encoded.Codec,
		chunk.Encoded.Bytes.ToByteView(),
		static_cast<uint32>(chunk.Bytes.Size()));
}

} // namespace CR

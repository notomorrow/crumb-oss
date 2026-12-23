// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "MessageTestHelpers.hpp"

#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Protocol/ContentMessages.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <utility>

using namespace CR;
using namespace CR::Test;

namespace {


WireChunk MakeChunk(uint64 seed, uint32 size)
{
	WireChunk chunk;
	chunk.Hash = MakeHash(seed);
	chunk.Codec = EChunkCodec::None;
	chunk.Size = size;
	chunk.Bytes = ByteBuffer(size);

	for (uint32 index = 0; index < size; index += 4093)
	{
		chunk.Bytes.ToByteView()[index] = static_cast<std::byte>(seed + index);
	}

	if (size > 0)
	{
		chunk.Bytes.ToByteView()[size - 1] = static_cast<std::byte>(seed);
	}

	return chunk;
}

ChunkedContent MakeContent(uint64 seed, size_t chunk_count, uint32 chunk_size)
{
	ChunkedContent content;
	content.Id = MakeHash(seed);

	for (size_t index = 0; index < chunk_count; ++index)
	{
		ContentChunk chunk;
		chunk.Hash = chunk_count == 1 ? content.Id : MakeHash(seed * 1'000'003 + index);
		chunk.Offset = content.Size;
		chunk.Size = chunk_size;
		content.Size += chunk_size;
		content.Chunks.PushBack(chunk);
	}

	return content;
}

bool SameContent(const ChunkedContent& left, const ChunkedContent& right)
{
	return left.Id == right.Id && left.Size == right.Size && left.Chunks == right.Chunks;
}

} // namespace

TEST_CASE("Content requests and answers round trip and refuse cuts, trailing bytes and too many hashes")
{
	GetChunkListsRequest lists;
	lists.Contents.PushBack(MakeHash(1));
	lists.Contents.PushBack(MakeHash(2));
	CHECK(RoundTrips(lists));
	CHECK(RejectsCutsAndTrailing(lists));

	HasChunksRequest has;
	HasChunksResponse missing;

	for (uint64 index = 0; index < 100; ++index)
	{
		has.Hashes.PushBack(MakeHash(index));

		if (index % 3 == 0)
		{
			missing.Missing.PushBack(MakeHash(index));
		}
	}

	CHECK(RoundTrips(has));
	CHECK(RejectsCutsAndTrailing(has, 5));
	CHECK(RoundTrips(missing));
	CHECK(RejectsCutsAndTrailing(missing, 5));

	GetChunksRequest get;
	get.Hashes = has.Hashes;
	CHECK(RoundTrips(get));
	CHECK(RejectsCutsAndTrailing(get, 5));

	PutChunksResponse stored;
	stored.StoredCount = 17;
	CHECK(RoundTrips(stored));
	CHECK(RejectsCutsAndTrailing(stored));

	HasChunksRequest too_many;

	for (uint64 index = 0; index <= kMaxHashesPerFrame; ++index)
	{
		too_many.Hashes.PushBack(MakeHash(index));
	}

	CHECK(IsRefused(too_many));
	GetChunksRequest too_many_get;
	too_many_get.Hashes = too_many.Hashes;
	CHECK(IsRefused(too_many_get));
	GetChunkListsRequest too_many_lists;
	too_many_lists.Contents = too_many.Hashes;
	CHECK(IsRefused(too_many_lists));
	too_many.Hashes.PopBack();
	CHECK(RoundTrips(too_many));
}

TEST_CASE("Chunks round trip in PutChunks and GetChunks, and a chunk whose sizes or codec are wrong is refused")
{
	PutChunksRequest put;
	put.Chunks.PushBack(MakeChunk(1, 1));
	put.Chunks.PushBack(MakeChunk(2, 0));
	put.Chunks.PushBack(MakeChunk(3, 70'000));
	WireChunk packed = MakeChunk(4, 300);
	packed.Codec = EChunkCodec::Zstd;
	packed.Size = 5000;
	put.Chunks.PushBack(std::move(packed));
	CHECK(RoundTrips(put));
	CHECK(RejectsCutsAndTrailing(put, 97));

	Result<PutChunksRequest> back = DecodeMessage<PutChunksRequest>(Encode(put).ToByteView());
	REQUIRE(back.has_value());
	REQUIRE(back->Chunks.Size() == 4);
	CHECK(back->Chunks[2].Bytes == put.Chunks[2].Bytes);
	CHECK(back->Chunks[3].Codec == EChunkCodec::Zstd);
	CHECK(back->Chunks[3].Size == 5000);
	CHECK(back->Chunks[3].Bytes.Size() == 300);

	GetChunksResponse got;
	got.Chunks.PushBack(MakeChunk(5, 1234));
	CHECK(RoundTrips(got));
	CHECK(RejectsCutsAndTrailing(got));
	CHECK(RoundTrips(GetChunksResponse{}));
	CHECK(IsRefused(PutChunksRequest{}));

	PutChunksRequest unknown_codec;
	unknown_codec.Chunks.PushBack(MakeChunk(1, 10));
	unknown_codec.Chunks[0].Codec = static_cast<EChunkCodec>(7);
	CHECK(IsRefused(unknown_codec));

	PutChunksRequest raw_size_differs;
	raw_size_differs.Chunks.PushBack(MakeChunk(1, 10));
	raw_size_differs.Chunks[0].Size = 11;
	CHECK(IsRefused(raw_size_differs));

	PutChunksRequest encoded_larger;
	encoded_larger.Chunks.PushBack(MakeChunk(1, 10));
	encoded_larger.Chunks[0].Codec = EChunkCodec::Zstd;
	encoded_larger.Chunks[0].Size = 9;
	CHECK(IsRefused(encoded_larger));

	ByteWriter too_large;
	too_large.Write(uint32(1));
	WriteWire(too_large, MakeHash(1));
	too_large.Write(EChunkCodec::None);
	too_large.Write(uint32(ChunkerSettings::kMaxChunkSizeLimit + 1));
	too_large.Write(uint32(0));
	CHECK_FALSE(DecodeMessage<PutChunksRequest>(too_large.View()).has_value());

	ByteWriter huge_bytes;
	huge_bytes.Write(uint32(1));
	WriteWire(huge_bytes, MakeHash(1));
	huge_bytes.Write(EChunkCodec::None);
	huge_bytes.Write(uint32(1000));
	huge_bytes.Write(uint32(1000));
	huge_bytes.Write(uint32(0));
	CHECK_FALSE(DecodeMessage<PutChunksRequest>(huge_bytes.View()).has_value());

	ByteWriter too_many;
	too_many.Write(uint32(kMaxChunksPerBatch + 1));
	CHECK_FALSE(DecodeMessage<PutChunksRequest>(too_many.View()).has_value());
}

TEST_CASE("The chunk batcher never passes a frame and round trips a mix of 1-byte and 4 MiB chunks")
{
	constexpr uint32 kLarge = 4 * 1024 * 1024;
	Array<WireChunk> chunks;
	Array<uint32> sizes;
	uint64 seed = 0;

	for (size_t round = 0; round < 6; ++round)
	{
		for (size_t index = 0; index < 300; ++index)
		{
			sizes.PushBack(1);
		}

		sizes.PushBack(kLarge);
		sizes.PushBack(round % 2 == 0 ? kLarge : 1);
	}

	sizes.PushBack(ChunkerSettings::kMaxChunkSizeLimit);
	sizes.PushBack(1);

	for (const uint32 size : sizes)
	{
		chunks.PushBack(MakeChunk(++seed, size));
	}

	Array<Array<WireChunk>> batches = PackChunkBatches(std::move(chunks));
	CHECK(batches.Size() >= 8);

	MemoryFramePipe pipe;
	size_t next = 0;

	for (Array<WireChunk>& batch : batches)
	{
		CHECK_FALSE(batch.IsEmpty());
		PutChunksRequest request;
		request.Chunks = std::move(batch);
		const ByteBuffer bytes = Encode(request);
		CHECK(bytes.Size() <= kMaxFramePayload);
		REQUIRE(SendMessage(pipe.Client(), next + 1, request).has_value());

		Result<Frame> frame = ReadFrame(pipe.Server());
		REQUIRE(frame.has_value());
		Result<PutChunksRequest> back = DecodeMessage<PutChunksRequest>(frame->Payload.ToByteView());
		REQUIRE(back.has_value());

		for (const WireChunk& chunk : back->Chunks)
		{
			REQUIRE(next < sizes.Size());
			CHECK(chunk.Size == sizes[next]);
			CHECK(chunk.Hash == MakeHash(next + 1));
			const WireChunk expected = MakeChunk(next + 1, sizes[next]);
			CHECK(chunk.Bytes == expected.Bytes);
			++next;
		}
	}

	CHECK(next == sizes.Size());

	ChunkBatcher batcher;
	CHECK(batcher.HasRoomFor(ChunkerSettings::kMaxChunkSizeLimit));
	batcher.Add(MakeChunk(1, kLarge));
	CHECK_FALSE(batcher.HasRoomFor(kLarge));
	CHECK(batcher.HasRoomFor(1));
	CHECK(batcher.WireSize() == ChunkBatcher::kEmptyWireSize + WireChunk::kOverheadWireSize + kLarge);
	CHECK(batcher.Take().Size() == 1);
	CHECK(batcher.IsEmpty());
	CHECK(batcher.WireSize() == ChunkBatcher::kEmptyWireSize);

	Array<WireChunk> tiny;

	for (size_t index = 0; index < kMaxChunksPerBatch + 10; ++index)
	{
		tiny.PushBack(MakeChunk(index, 1));
	}

	Array<Array<WireChunk>> tiny_batches = PackChunkBatches(std::move(tiny));
	REQUIRE(tiny_batches.Size() == 2);
	CHECK(tiny_batches[0].Size() == kMaxChunksPerBatch);
	CHECK(tiny_batches[1].Size() == 10);
}

TEST_CASE("Chunk lists stream over several frames, splitting a long list, and gather back whole")
{
	Array<ChunkedContent> contents;
	contents.PushBack(MakeContent(1, 1, 300));
	contents.PushBack(MakeContent(2, 40'000, 256 * 1024));
	contents.PushBack(MakeContent(3, 1, 0));

	for (uint64 index = 0; index < 1500; ++index)
	{
		contents.PushBack(MakeContent(100 + index, 1 + index % 3, 1000));
	}

	MemoryFramePipe pipe;
	ChunkListSender sender(pipe.Server(), 8);

	for (const ChunkedContent& content : contents)
	{
		REQUIRE(sender.Add(content).has_value());
	}

	REQUIRE(sender.Finish().has_value());

	Result<Array<ChunkedContent>, RemoteError> back = ReceiveChunkLists(pipe.Client(), 8);
	REQUIRE(back.has_value());
	REQUIRE(back->Size() == contents.Size());

	for (size_t index = 0; index < contents.Size(); ++index)
	{
		CAPTURE(index);
		CHECK(SameContent((*back)[index], contents[index]));
	}

	CHECK(pipe.PendingToClient() == 0);

	MemoryFramePipe empty_pipe;
	ChunkListSender empty_sender(empty_pipe.Server(), 1);
	REQUIRE(empty_sender.Finish().has_value());
	Result<Array<ChunkedContent>, RemoteError> none = ReceiveChunkLists(empty_pipe.Client(), 1);
	REQUIRE(none.has_value());
	CHECK(none->IsEmpty());

	ChunkListSender refusing(empty_pipe.Server(), 2);
	CHECK_FALSE(refusing.Add(ChunkedContent{}).has_value());
}

TEST_CASE("Chunk list pieces that don't follow on, end short or don't add up are refused")
{
	const ChunkedContent content = MakeContent(7, 4, 100);

	const auto make_piece = [&content](uint32 first, uint32 count) {
		ChunkListPiece piece;
		piece.ContentId = content.Id;
		piece.ContentSize = content.Size;
		piece.TotalChunks = static_cast<uint32>(content.Chunks.Size());
		piece.FirstChunk = first;
		piece.FirstOffset = content.Chunks[first].Offset;

		for (uint32 index = first; index < first + count; ++index)
		{
			piece.Chunks.PushBack(content.Chunks[index]);
		}

		return piece;
	};

	{
		GetChunkListsResponse frame;
		frame.Pieces.PushBack(make_piece(0, 2));
		CHECK(RoundTrips(frame));
		CHECK(RejectsCutsAndTrailing(frame));
		GetChunkListsResponse second;
		second.Pieces.PushBack(make_piece(2, 2));
		ChunkListAssembler assembler;
		REQUIRE(assembler.Add(std::move(frame)).has_value());
		REQUIRE(assembler.Add(std::move(second)).has_value());
		Result<Array<ChunkedContent>> whole = assembler.Finish();
		REQUIRE(whole.has_value());
		CHECK(SameContent((*whole)[0], content));
	}

	{
		GetChunkListsResponse frame;
		frame.Pieces.PushBack(make_piece(0, 2));
		frame.Pieces.PushBack(make_piece(3, 1));
		ChunkListAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(frame)).has_value());
	}

	{
		GetChunkListsResponse frame;
		frame.Pieces.PushBack(make_piece(0, 3));
		ChunkListAssembler assembler;
		REQUIRE(assembler.Add(std::move(frame)).has_value());
		CHECK_FALSE(assembler.Finish().has_value());
	}

	{
		GetChunkListsResponse frame;
		frame.Pieces.PushBack(make_piece(1, 3));
		ChunkListAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(frame)).has_value());
	}

	{
		GetChunkListsResponse frame;
		ChunkListPiece piece = make_piece(0, 4);
		piece.ContentSize += 1;
		frame.Pieces.PushBack(piece);
		ChunkListAssembler assembler;
		REQUIRE(assembler.Add(std::move(frame)).has_value());
		CHECK_FALSE(assembler.Finish().has_value());
	}

	{
		const ChunkedContent single = MakeContent(8, 1, 10);
		GetChunkListsResponse frame;
		ChunkListPiece piece;
		piece.ContentId = MakeHash(999);
		piece.ContentSize = 10;
		piece.TotalChunks = 1;
		piece.Chunks = single.Chunks;
		frame.Pieces.PushBack(piece);
		ChunkListAssembler assembler;
		REQUIRE(assembler.Add(std::move(frame)).has_value());
		CHECK_FALSE(assembler.Finish().has_value());
	}

	{
		GetChunkListsResponse no_chunks;
		ChunkListPiece piece = make_piece(0, 1);
		piece.Chunks.Clear();
		no_chunks.Pieces.PushBack(piece);
		CHECK(IsRefused(no_chunks));

		GetChunkListsResponse past_total;
		ChunkListPiece over = make_piece(0, 4);
		over.TotalChunks = 3;
		past_total.Pieces.PushBack(over);
		CHECK(IsRefused(past_total));

		GetChunkListsResponse zero_total;
		ChunkListPiece zero = make_piece(0, 1);
		zero.TotalChunks = 0;
		zero_total.Pieces.PushBack(zero);
		CHECK(IsRefused(zero_total));
	}

	{
		const ChunkedContent big = MakeContent(9, kMaxChunkEntriesPerFrame, 10);
		GetChunkListsResponse frame;
		ChunkListPiece piece;
		piece.ContentId = big.Id;
		piece.ContentSize = big.Size + 10;
		piece.TotalChunks = static_cast<uint32>(kMaxChunkEntriesPerFrame + 1);
		piece.Chunks = big.Chunks;
		frame.Pieces.PushBack(piece);
		CHECK(RoundTrips(frame));

		ChunkListPiece extra;
		extra.ContentId = MakeHash(10);
		extra.ContentSize = 10;
		extra.TotalChunks = 1;
		extra.Chunks.PushBack(ContentChunk{MakeHash(10), 0, 10});
		frame.Pieces.PushBack(extra);
		CHECK(IsRefused(frame));
	}
}

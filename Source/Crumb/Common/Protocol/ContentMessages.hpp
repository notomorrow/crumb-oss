// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/RemoteError.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

namespace CR {

class FrameStream;

void WriteWireChunkEntries(ByteWriter& writer, Span<const ContentChunk> chunks);

Result<> ReadWireChunkEntries(
	MemoryByteReader& reader,
	Array<ContentChunk>& out_chunks,
	size_t max_count,
	uint64 first_offset,
	StringView field);

struct ChunkListPiece
{
	static constexpr size_t kMinWireSize = ContentHash::kSize + 8 + 4 + 4 + 8 + 4;

	ContentHash ContentId;
	uint64 ContentSize = 0;
	uint32 TotalChunks = 0;
	uint32 FirstChunk = 0;
	uint64 FirstOffset = 0;
	Array<ContentChunk> Chunks;

	bool operator==(const ChunkListPiece& other) const = default;
};

void WriteWire(ByteWriter& writer, const ChunkListPiece& piece);
Result<> ReadWire(MemoryByteReader& reader, ChunkListPiece& out_piece, StringView field);

struct WireChunk
{
	static constexpr size_t kOverheadWireSize = ContentHash::kSize + 1 + 4 + 4;
	static constexpr size_t kMinWireSize = kOverheadWireSize;

	ContentHash Hash;
	EChunkCodec Codec = EChunkCodec::None;
	uint32 Size = 0;
	ByteBuffer Bytes;

	CR_FORCEINLINE size_t WireSize() const
	{
		return kOverheadWireSize + Bytes.Size();
	}
};

void WriteWire(ByteWriter& writer, const WireChunk& chunk);

Result<> ReadWire(MemoryByteReader& reader, WireChunk& out_chunk, StringView field);

inline constexpr size_t kMaxChunksPerBatch = 65'536;

inline constexpr size_t kMaxChunkListPiecesPerFrame = 1024;

struct GetChunkListsRequest
{
	static constexpr EMessageType kType = EMessageType::GetChunkLists;

	Array<ContentHash> Contents;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetChunkListsResponse
{
	static constexpr EMessageType kType = EMessageType::GetChunkLists;

	Array<ChunkListPiece> Pieces;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct HasChunksRequest
{
	static constexpr EMessageType kType = EMessageType::HasChunks;

	Array<ContentHash> Hashes;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct HasChunksResponse
{
	static constexpr EMessageType kType = EMessageType::HasChunks;

	Array<ContentHash> Missing;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct PutChunksRequest
{
	static constexpr EMessageType kType = EMessageType::PutChunks;

	Array<WireChunk> Chunks;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct PutChunksResponse
{
	static constexpr EMessageType kType = EMessageType::PutChunks;

	uint32 StoredCount = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetChunksRequest
{
	static constexpr EMessageType kType = EMessageType::GetChunks;

	Array<ContentHash> Hashes;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetChunksResponse
{
	static constexpr EMessageType kType = EMessageType::GetChunks;

	Array<WireChunk> Chunks;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

class ChunkBatcher
{
public:
	static constexpr size_t kEmptyWireSize = 4;

	bool HasRoomFor(size_t encoded_size) const;

	void Add(WireChunk&& chunk);

	Array<WireChunk> Take();

	CR_FORCEINLINE bool IsEmpty() const
	{
		return mChunks.IsEmpty();
	}

	CR_FORCEINLINE size_t WireSize() const
	{
		return mWireSize;
	}

private:
	Array<WireChunk> mChunks;
	size_t mWireSize = kEmptyWireSize;
};

Array<Array<WireChunk>> PackChunkBatches(Array<WireChunk>&& chunks);

class ChunkListSender
{
public:
	ChunkListSender(FrameStream& stream, uint64 request_id) : mStream(stream), mRequestId(request_id) {}

	Result<> Add(const ChunkedContent& content);

	Result<> Finish();

private:
	Result<> Flush(bool more);

	FrameStream& mStream;
	uint64 mRequestId = 0;
	GetChunkListsResponse mFrame;
	size_t mEntryCount = 0;
};

class ChunkListAssembler
{
public:
	Result<> Add(GetChunkListsResponse&& frame);

	Result<Array<ChunkedContent>> Finish();

private:
	Result<> FinishLast();

	Array<ChunkedContent> mContents;
	uint32 mExpectedChunks = 0;
};

Result<Array<ChunkedContent>, RemoteError> ReceiveChunkLists(FrameStream& stream, uint64 request_id);

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/ContentMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

#include <algorithm>
#include <utility>

namespace CR {

namespace {

static_assert(
	ChunkBatcher::kEmptyWireSize + WireChunk::kOverheadWireSize + ChunkerSettings::kMaxChunkSizeLimit <=
		kMaxFramePayload,
	"A chunk at its largest must fit a batch of its own");
static_assert(
	kMaxChunkListPiecesPerFrame * ChunkListPiece::kMinWireSize + kMaxChunkEntriesPerFrame * kChunkEntryWireSize + kFrameHeadroom <=
		kMaxFramePayload,
	"A GetChunkLists frame with the most pieces and chunks must fit");

} // namespace

void WriteWireChunkEntries(ByteWriter& writer, Span<const ContentChunk> chunks)
{
	writer.Reserve(writer.Size() + sizeof(uint32) + chunks.Size() * kChunkEntryWireSize);
	writer.Write(static_cast<uint32>(chunks.Size()));

	for (const ContentChunk& chunk : chunks)
	{
		WriteWire(writer, chunk.Hash);
		writer.Write(chunk.Size);
	}
}

Result<> ReadWireChunkEntries(
	MemoryByteReader& reader,
	Array<ContentChunk>& out_chunks,
	size_t max_count,
	uint64 first_offset,
	StringView field)
{
	CR_TRY_ASSIGN(const uint32 count, ReadWireCount(reader, max_count, kChunkEntryWireSize, field));
	out_chunks.Clear();
	out_chunks.Reserve(count);
	uint64 offset = first_offset;

	for (uint32 index = 0; index < count; ++index)
	{
		ContentChunk& chunk = out_chunks.EmplaceBack();
		CR_TRY(ReadWire(reader, chunk.Hash, field));
		CR_TRY(ReadWire(reader, chunk.Size, field));

		if (chunk.Size > ChunkerSettings::kMaxChunkSizeLimit)
		{
			return CR_MAKE_ERROR(
				"A message gives a chunk of {} bytes in {}, more than the {} allowed",
				chunk.Size,
				field,
				ChunkerSettings::kMaxChunkSizeLimit);
		}

		chunk.Offset = offset;
		offset += chunk.Size;
	}

	return {};
}

void WriteWire(ByteWriter& writer, const ChunkListPiece& piece)
{
	WriteWire(writer, piece.ContentId);
	writer.Write(piece.ContentSize);
	writer.Write(piece.TotalChunks);
	writer.Write(piece.FirstChunk);
	writer.Write(piece.FirstOffset);
	WriteWireChunkEntries(writer, piece.Chunks);
}

Result<> ReadWire(MemoryByteReader& reader, ChunkListPiece& out_piece, StringView field)
{
	CR_TRY(ReadWire(reader, out_piece.ContentId, field));
	CR_TRY(ReadWire(reader, out_piece.ContentSize, "a content's size"));
	CR_TRY(ReadWire(reader, out_piece.TotalChunks, "a content's chunk count"));
	CR_TRY(ReadWire(reader, out_piece.FirstChunk, "a piece's first chunk"));
	CR_TRY(ReadWire(reader, out_piece.FirstOffset, "a piece's first offset"));
	CR_TRY(ReadWireChunkEntries(
		reader,
		out_piece.Chunks,
		kMaxChunkEntriesPerFrame,
		out_piece.FirstOffset,
		"a content's chunks"));

	if (out_piece.TotalChunks == 0 || out_piece.TotalChunks > kMaxContentChunks)
	{
		return CR_MAKE_ERROR("A message gives a content {} chunks, which isn't 1 to {}", out_piece.TotalChunks, kMaxContentChunks);
	}

	if (out_piece.Chunks.IsEmpty() || out_piece.Chunks.Size() > out_piece.TotalChunks || out_piece.FirstChunk > out_piece.TotalChunks - out_piece.Chunks.Size())
	{
		return CR_MAKE_ERROR(
			"A message gives a piece of {} chunks from chunk {} of a content of {}",
			out_piece.Chunks.Size(),
			out_piece.FirstChunk,
			out_piece.TotalChunks);
	}

	return {};
}

void WriteWire(ByteWriter& writer, const WireChunk& chunk)
{
	WriteWire(writer, chunk.Hash);
	writer.Write(chunk.Codec);
	writer.Write(chunk.Size);
	writer.Write(static_cast<uint32>(chunk.Bytes.Size()));
	writer.WriteView(chunk.Bytes.ToByteView());
}

Result<> ReadWire(MemoryByteReader& reader, WireChunk& out_chunk, StringView field)
{
	CR_TRY(ReadWire(reader, out_chunk.Hash, field));
	CR_TRY(ReadWireChunkCodec(reader, out_chunk.Codec, "a chunk's codec"));
	CR_TRY(ReadWire(reader, out_chunk.Size, "a chunk's size"));

	if (out_chunk.Size > ChunkerSettings::kMaxChunkSizeLimit)
	{
		return CR_MAKE_ERROR(
			"A message gives a chunk of {} bytes, more than the {} allowed",
			out_chunk.Size,
			ChunkerSettings::kMaxChunkSizeLimit);
	}

	uint32 encoded_size = 0;
	CR_TRY(ReadWire(reader, encoded_size, "a chunk's encoded size"));

	if (encoded_size > out_chunk.Size || (out_chunk.Codec == EChunkCodec::None && encoded_size != out_chunk.Size))
	{
		return CR_MAKE_ERROR(
			"A message gives a chunk of {} bytes as {} encoded bytes, which its codec can't be",
			out_chunk.Size,
			encoded_size);
	}

	ConstByteView bytes;
	CR_TRY(ReadWireView(reader, encoded_size, bytes, "a chunk's bytes"));
	out_chunk.Bytes = ByteBuffer(bytes);

	return {};
}

void GetChunkListsRequest::Write(ByteWriter& writer) const
{
	WriteWireHashes(writer, Contents);
}

Result<> GetChunkListsRequest::Read(MemoryByteReader& reader)
{
	return ReadWireHashes(reader, Contents, kMaxHashesPerFrame, "content ids");
}

void GetChunkListsResponse::Write(ByteWriter& writer) const
{
	size_t total_size = sizeof(uint32);

	for (const ChunkListPiece& piece : Pieces)
	{
		total_size += ChunkListPiece::kMinWireSize + piece.Chunks.Size() * kChunkEntryWireSize;
	}

	writer.Reserve(writer.Size() + total_size);
	WriteWireRecords(writer, Pieces);
}

Result<> GetChunkListsResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireRecords(reader, Pieces, kMaxChunkListPiecesPerFrame, "the content id"));
	size_t entries = 0;

	for (const ChunkListPiece& piece : Pieces)
	{
		entries += piece.Chunks.Size();
	}

	if (entries > kMaxChunkEntriesPerFrame)
	{
		return CR_MAKE_ERROR(
			"A GetChunkLists frame holds {} chunks, more than the {} allowed",
			entries,
			kMaxChunkEntriesPerFrame);
	}

	return {};
}

void HasChunksRequest::Write(ByteWriter& writer) const
{
	WriteWireHashes(writer, Hashes);
}

Result<> HasChunksRequest::Read(MemoryByteReader& reader)
{
	return ReadWireHashes(reader, Hashes, kMaxHashesPerFrame, "chunk hashes");
}

void HasChunksResponse::Write(ByteWriter& writer) const
{
	WriteWireHashes(writer, Missing);
}

Result<> HasChunksResponse::Read(MemoryByteReader& reader)
{
	return ReadWireHashes(reader, Missing, kMaxHashesPerFrame, "missing chunk hashes");
}

void PutChunksRequest::Write(ByteWriter& writer) const
{
	size_t total_size = sizeof(uint32);

	for (const WireChunk& chunk : Chunks)
	{
		total_size += chunk.WireSize();
	}

	writer.Reserve(writer.Size() + total_size);
	WriteWireRecords(writer, Chunks);
}

Result<> PutChunksRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireRecords(reader, Chunks, kMaxChunksPerBatch, "a chunk's hash"));

	if (Chunks.IsEmpty())
	{
		return CR_MAKE_ERROR("A PutChunks request holds no chunks");
	}

	return {};
}

void PutChunksResponse::Write(ByteWriter& writer) const
{
	writer.Write(StoredCount);
}

Result<> PutChunksResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, StoredCount, "the stored chunk count");
}

void GetChunksRequest::Write(ByteWriter& writer) const
{
	WriteWireHashes(writer, Hashes);
}

Result<> GetChunksRequest::Read(MemoryByteReader& reader)
{
	return ReadWireHashes(reader, Hashes, kMaxHashesPerFrame, "chunk hashes");
}

void GetChunksResponse::Write(ByteWriter& writer) const
{
	size_t total_size = sizeof(uint32);

	for (const WireChunk& chunk : Chunks)
	{
		total_size += chunk.WireSize();
	}

	writer.Reserve(writer.Size() + total_size);
	WriteWireRecords(writer, Chunks);
}

Result<> GetChunksResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Chunks, kMaxChunksPerBatch, "a chunk's hash");
}

bool ChunkBatcher::HasRoomFor(size_t encoded_size) const
{
	if (mChunks.Size() >= kMaxChunksPerBatch)
	{
		return false;
	}

	if (mWireSize > kMaxFramePayload || WireChunk::kOverheadWireSize > kMaxFramePayload - mWireSize)
	{
		return false;
	}

	return encoded_size <= kMaxFramePayload - mWireSize - WireChunk::kOverheadWireSize;
}

void ChunkBatcher::Add(WireChunk&& chunk)
{
	CR_ASSERT(HasRoomFor(chunk.Bytes.Size()), "A chunk was added to a batch without room for it");
	mWireSize += chunk.WireSize();
	mChunks.PushBack(std::move(chunk));
}

Array<WireChunk> ChunkBatcher::Take()
{
	Array<WireChunk> chunks = std::move(mChunks);
	mChunks = Array<WireChunk>();
	mWireSize = kEmptyWireSize;

	return chunks;
}

Array<Array<WireChunk>> PackChunkBatches(Array<WireChunk>&& chunks)
{
	Array<Array<WireChunk>> batches;
	ChunkBatcher batcher;

	for (WireChunk& chunk : chunks)
	{
		if (!batcher.HasRoomFor(chunk.Bytes.Size()))
		{
			batches.PushBack(batcher.Take());
		}

		batcher.Add(std::move(chunk));
	}

	if (!batcher.IsEmpty())
	{
		batches.PushBack(batcher.Take());
	}

	chunks.Clear();

	return batches;
}

Result<> ChunkListSender::Add(const ChunkedContent& content)
{
	if (content.Chunks.IsEmpty() || content.Chunks.Size() > kMaxContentChunks)
	{
		return CR_MAKE_ERROR("The content {} has {} chunks, which can't be sent", content.Id, content.Chunks.Size());
	}

	size_t next = 0;

	while (next < content.Chunks.Size())
	{
		if (mFrame.Pieces.Size() == kMaxChunkListPiecesPerFrame || mEntryCount == kMaxChunkEntriesPerFrame)
		{
			CR_TRY(Flush(true));
		}

		const size_t count = std::min(content.Chunks.Size() - next, kMaxChunkEntriesPerFrame - mEntryCount);
		ChunkListPiece& piece = mFrame.Pieces.EmplaceBack();
		piece.ContentId = content.Id;
		piece.ContentSize = content.Size;
		piece.TotalChunks = static_cast<uint32>(content.Chunks.Size());
		piece.FirstChunk = static_cast<uint32>(next);
		piece.FirstOffset = content.Chunks[next].Offset;
		piece.Chunks.Reserve(count);

		for (size_t index = next; index < next + count; ++index)
		{
			piece.Chunks.PushBack(content.Chunks[index]);
		}

		next += count;
		mEntryCount += count;
	}

	return {};
}

Result<> ChunkListSender::Finish()
{
	return Flush(false);
}

Result<> ChunkListSender::Flush(bool more)
{
	CR_TRY(SendMessage(mStream, mRequestId, mFrame, more ? EFrameFlags::More : EFrameFlags::None));
	mFrame.Pieces.Clear();
	mEntryCount = 0;

	return {};
}

Result<> ChunkListAssembler::Add(GetChunkListsResponse&& frame)
{
	for (ChunkListPiece& piece : frame.Pieces)
	{
		const bool is_continuing = !mContents.IsEmpty() && mContents.Back().Chunks.Size() < mExpectedChunks;

		if (!is_continuing)
		{
			if (!mContents.IsEmpty())
			{
				CR_TRY(FinishLast());
			}

			if (mContents.Size() >= kMaxHashesPerFrame)
			{
				return CR_MAKE_ERROR("A chunk list response carries more than {} contents", kMaxHashesPerFrame);
			}

			if (piece.FirstChunk != 0 || piece.FirstOffset != 0)
			{
				return CR_MAKE_ERROR("The chunk list of {} starts at chunk {}", piece.ContentId, piece.FirstChunk);
			}

			ChunkedContent& content = mContents.EmplaceBack();
			content.Id = piece.ContentId;
			content.Size = piece.ContentSize;
			mExpectedChunks = piece.TotalChunks;
		}

		ChunkedContent& content = mContents.Back();
		const uint64 offset = content.Chunks.IsEmpty() ? 0 : content.Chunks.Back().Offset + content.Chunks.Back().Size;

		if (piece.ContentId != content.Id || piece.ContentSize != content.Size || piece.TotalChunks != mExpectedChunks || piece.FirstChunk != content.Chunks.Size() || piece.FirstOffset != offset)
		{
			return CR_MAKE_ERROR("A piece of the chunk list of {} doesn't follow on from the one before", content.Id);
		}

		if (piece.Chunks.Size() > mExpectedChunks - content.Chunks.Size())
		{
			return CR_MAKE_ERROR("A piece of the chunk list of {} runs past its {} chunks", content.Id, mExpectedChunks);
		}

		content.Chunks.Reserve(content.Chunks.Size() + piece.Chunks.Size());

		for (const ContentChunk& chunk : piece.Chunks)
		{
			content.Chunks.PushBack(chunk);
		}
	}

	return {};
}

Result<Array<ChunkedContent>> ChunkListAssembler::Finish()
{
	if (!mContents.IsEmpty())
	{
		CR_TRY(FinishLast());
	}

	return std::move(mContents);
}

Result<> ChunkListAssembler::FinishLast()
{
	const ChunkedContent& content = mContents.Back();

	if (content.Chunks.Size() != mExpectedChunks)
	{
		return CR_MAKE_ERROR(
			"The chunk list of {} ends after {} of its {} chunks",
			content.Id,
			content.Chunks.Size(),
			mExpectedChunks);
	}

	const ContentChunk& last = content.Chunks.Back();

	if (last.Offset + last.Size != content.Size)
	{
		return CR_MAKE_ERROR(
			"The chunks of {} add up to {} bytes where the content is {}",
			content.Id,
			last.Offset + last.Size,
			content.Size);
	}

	if (content.Chunks.Size() == 1 && content.Chunks[0].Hash != content.Id)
	{
		return CR_MAKE_ERROR("The one chunk of {} has a different hash from the content", content.Id);
	}

	return {};
}

Result<Array<ChunkedContent>, RemoteError> ReceiveChunkLists(FrameStream& stream, uint64 request_id)
{
	ChunkListAssembler assembler;
	CR_TRY(ReceiveMessageStream<GetChunkListsResponse>(stream, request_id, [&assembler](GetChunkListsResponse&& frame) {
		return assembler.Add(std::move(frame));
	}));
	CR_TRY_ASSIGN(Array<ChunkedContent> contents, assembler.Finish());

	return contents;
}

} // namespace CR

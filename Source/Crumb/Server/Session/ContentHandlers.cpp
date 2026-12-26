// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/RequestHandlers.hpp>

#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Protocol/ContentMessages.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

namespace {

Array<ContentHash> Distinct(const Array<ContentHash>& hashes)
{
	Array<ContentHash> distinct;
	distinct.Reserve(hashes.Size());
	HashSet<ContentHash> seen;

	for (const ContentHash& hash : hashes)
	{
		if (seen.Insert(hash))
		{
			distinct.PushBack(hash);
		}
	}

	return distinct;
}

DepotError ExplainRefusedPut(const PutChunksRequest& put, const Error& error)
{
	for (const WireChunk& chunk : put.Chunks)
	{
		Result<> verified = VerifyChunk(chunk.Codec, chunk.Bytes.ToByteView(), chunk.Size, chunk.Hash);

		if (!verified.has_value())
		{
			return CR_MAKE_DEPOT_ERROR(
				ContentMismatch,
				"The chunk {} doesn't match its hash and size, so none of the request was stored: {}",
				chunk.Hash,
				verified.error().Message());
		}
	}

	return DepotError(error);
}

} // namespace

DepotResult<> HandleGetChunkLists(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const GetChunkListsRequest get, DecodeRequest<GetChunkListsRequest>(session, request));
	const Array<ContentHash> contents = Distinct(get.Contents);
	ChunkListSender sender(session.GetStream(), request.Header.RequestId);

	CR_TRY(session.GetDepot().ForEachChunkList(contents, [&sender](const ChunkedContent& content) -> Result<> {
		return sender.Add(content);
	}));
	CR_TRY(sender.Finish());

	return {};
}

DepotResult<> HandleHasChunks(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const HasChunksRequest has, DecodeRequest<HasChunksRequest>(session, request));
	const Array<ContentHash> hashes = Distinct(has.Hashes);

	HasChunksResponse response;
	CR_TRY(session.GetDepot().FindMissingChunks(hashes, response.Missing));

	return SendResponse(session, request, response);
}

DepotResult<> HandlePutChunks(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const PutChunksRequest put, DecodeRequest<PutChunksRequest>(session, request));
	ChunkStore& store = session.GetStore();

	Array<ChunkToPut> chunks;
	chunks.Reserve(put.Chunks.Size());

	for (const WireChunk& chunk : put.Chunks)
	{
		ChunkToPut& entry = chunks.EmplaceBack();
		entry.Hash = chunk.Hash;
		entry.Codec = chunk.Codec;
		entry.Encoded = chunk.Bytes.ToByteView();
		entry.Size = chunk.Size;
	}

	Array<bool> written;

	if (Result<> stored = store.PutMany(chunks, written, session.GetTasks()); !stored.has_value())
	{
		return ExplainRefusedPut(put, stored.error());
	}

	PutChunksResponse response;
	Array<DepotChunk> records;
	records.Reserve(put.Chunks.Size());
	Array<ContentHash> preexisting;

	for (size_t index = 0; index < put.Chunks.Size(); ++index)
	{
		const WireChunk& chunk = put.Chunks[index];

		if (written[index])
		{
			DepotChunk& record = records.EmplaceBack();
			record.Hash = chunk.Hash;
			record.Size = chunk.Size;
			record.StoredSize = chunk.Bytes.Size();
			record.Codec = chunk.Codec;
			record.Location = chunk.Bytes.Size() < ChunkStore::kSmallChunkLimit ? EChunkLocation::Small : EChunkLocation::Loose;
			++response.StoredCount;
		}
		else
		{
			preexisting.PushBack(chunk.Hash);
		}
	}

	if (!preexisting.IsEmpty())
	{
		const Array<ContentHash> distinct_existing = Distinct(preexisting);
		Array<ContentHash> unrecorded;
		CR_TRY(session.GetDepot().FindMissingChunks(distinct_existing, unrecorded));

		for (const ContentHash& hash : unrecorded)
		{
			CR_TRY_ASSIGN(Optional<StoredChunk> stored, store.Get(hash));

			if (stored.HasValue())
			{
				DepotChunk& record = records.EmplaceBack();
				record.Hash = hash;
				record.Size = stored->Size;
				record.StoredSize = stored->Bytes.Size();
				record.Codec = stored->Codec;
				record.Location =
					stored->Bytes.Size() < ChunkStore::kSmallChunkLimit ? EChunkLocation::Small : EChunkLocation::Loose;
			}
		}
	}

	if (!records.IsEmpty())
	{
		CR_TRY(session.GetDepot().RecordStagedChunks(records, Depot::NowSeconds()));
	}

	return SendResponse(session, request, response);
}

DepotResult<> HandleGetChunks(ServerSession& session, const Frame& request)
{
	CR_TRY_ASSIGN(const GetChunksRequest get, DecodeRequest<GetChunksRequest>(session, request));
	const Array<ContentHash> hashes = Distinct(get.Hashes);
	ChunkStore& store = session.GetStore();
	TaskSystem* tasks = session.GetTasks();
	const bool parallel = tasks != nullptr && tasks->IsRunning() && hashes.Size() >= 2;
	ChunkBatcher batcher;
	GetChunksResponse response;

	const auto push_chunk = [&](const ContentHash& hash, Optional<StoredChunk>& stored) -> DepotResult<> {
		if (!stored.HasValue())
		{
			return CR_MAKE_DEPOT_ERROR(NotFound, "The server holds no chunk {}", hash);
		}

		if (!batcher.HasRoomFor(stored->Bytes.Size()))
		{
			response.Chunks = batcher.Take();
			CR_TRY(SendResponseFrame(session, request, response, true));
			response.Chunks.Clear();
		}

		WireChunk chunk;
		chunk.Hash = hash;
		chunk.Codec = stored->Codec;
		chunk.Size = stored->Size;
		chunk.Bytes = std::move(stored->Bytes);
		batcher.Add(std::move(chunk));

		return {};
	};

	if (parallel)
	{
		constexpr size_t kReadBatchSize = 16;

		for (size_t start = 0; start < hashes.Size(); start += kReadBatchSize)
		{
			const size_t count = std::min(kReadBatchSize, hashes.Size() - start);
			Array<Result<Optional<StoredChunk>>> fetched;
			fetched.Resize(count);

			tasks->ParallelForEach(static_cast<uint32>(count), [&](uint32 offset) {
				fetched[offset] = store.Get(hashes[start + offset]);
			});

			for (size_t offset = 0; offset < count; ++offset)
			{
				if (!fetched[offset].has_value())
				{
					return DepotError(std::move(fetched[offset].error()));
				}

				CR_TRY(push_chunk(hashes[start + offset], *fetched[offset]));
			}
		}
	}
	else
	{
		for (const ContentHash& hash : hashes)
		{
			CR_TRY_ASSIGN(Optional<StoredChunk> stored, store.Get(hash));
			CR_TRY(push_chunk(hash, stored));
		}
	}

	response.Chunks = batcher.Take();

	return SendResponse(session, request, response);
}

} // namespace CR

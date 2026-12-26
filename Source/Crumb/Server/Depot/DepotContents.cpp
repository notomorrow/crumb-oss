// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/Depot.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Server/Depot/DepotContentRows.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

using namespace DepotDetail;

DepotResult<> Depot::RecordContents(Span<const ChunkedContent> contents)
{
	Array<ChunkedContentView> views;
	views.Reserve(contents.Size());

	for (const ChunkedContent& content : contents)
	{
		CR_TRY(ValidateChunkedContent(content));
		ChunkedContentView& view = views.EmplaceBack();
		view.Id = content.Id;
		view.Size = content.Size;
		view.Chunks = Span<const ContentChunk>(content.Chunks.Data(), content.Chunks.Size());
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY(InsertContents(writer.Get(), views));
	CR_TRY(transaction.Commit());

	return {};
}

DepotResult<> Depot::SetContentVerified(const ContentHash& id, bool matches)
{
	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));

	if (matches)
	{
		CR_TRY_ASSIGN(Statement verify, writer->Prepare("UPDATE Contents SET Verified = 1 WHERE Id = ?1"));
		CR_TRY(verify.BindBlob(1, HashBlob(id)));
		CR_TRY(verify.Run());
	}
	else
	{
		CR_TRY_ASSIGN(
			Statement chunks,
			writer->Prepare("DELETE FROM ContentChunks WHERE Content = ?1 "
			                "AND EXISTS (SELECT 1 FROM Contents WHERE Id = ?1 AND Verified = 0)"));
		CR_TRY(chunks.BindBlob(1, HashBlob(id)));
		CR_TRY(chunks.Run());
		CR_TRY_ASSIGN(Statement content, writer->Prepare("DELETE FROM Contents WHERE Id = ?1 AND Verified = 0"));
		CR_TRY(content.BindBlob(1, HashBlob(id)));
		CR_TRY(content.Run());
	}

	CR_TRY(transaction.Commit());

	return {};
}

DepotResult<> Depot::SetVerifiedContent(const ChunkedContent& content, bool matches)
{
	const DepotVerifiedContent single{&content, matches};

	return SetVerifiedContents(Span<const DepotVerifiedContent>(&single, 1));
}

DepotResult<> Depot::SetVerifiedContents(Span<const DepotVerifiedContent> updates)
{
	if (updates.IsEmpty())
	{
		return {};
	}

	for (const DepotVerifiedContent& item : updates)
	{
		if (item.bMatches)
		{
			CR_TRY(ValidateChunkedContent(*item.pContent));
		}
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));
	CR_TRY_ASSIGN(Statement find, writer->Prepare("SELECT Size, Verified FROM Contents WHERE Id = ?1"));
	CR_TRY_ASSIGN(Statement delete_chunks, writer->Prepare("DELETE FROM ContentChunks WHERE Content = ?1"));
	CR_TRY_ASSIGN(
		Statement delete_unverified_chunks,
		writer->Prepare("DELETE FROM ContentChunks WHERE Content = ?1 "
		                "AND EXISTS (SELECT 1 FROM Contents WHERE Id = ?1 AND Verified = 0)"));
	CR_TRY_ASSIGN(Statement delete_unverified, writer->Prepare("DELETE FROM Contents WHERE Id = ?1 AND Verified = 0"));
	CR_TRY_ASSIGN(
		Statement update,
		writer->Prepare("UPDATE Contents SET Size = ?2, NumChunks = ?3, Verified = 1 WHERE Id = ?1 AND Verified = 0"));
	CR_TRY_ASSIGN(
		Statement insert,
		writer->Prepare("INSERT INTO Contents (Id, Size, NumChunks, Verified) VALUES (?1, ?2, ?3, 1)"));
	CR_TRY_ASSIGN(
		Statement insert_chunk,
		writer->Prepare("INSERT INTO ContentChunks (Content, Idx, Chunk, Offset, Size) VALUES (?1, ?2, ?3, ?4, ?5)"));

	for (const DepotVerifiedContent& item : updates)
	{
		const ChunkedContent& content = *item.pContent;

		if (!item.bMatches)
		{
			delete_unverified_chunks.Reset();
			CR_TRY(delete_unverified_chunks.BindBlob(1, HashBlob(content.Id)));
			CR_TRY(delete_unverified_chunks.Run());

			delete_unverified.Reset();
			CR_TRY(delete_unverified.BindBlob(1, HashBlob(content.Id)));
			CR_TRY(delete_unverified.Run());
			continue;
		}

		find.Reset();
		CR_TRY(find.BindBlob(1, HashBlob(content.Id)));
		CR_TRY_ASSIGN(const bool exists, find.Step());
		const bool already_verified = exists && find.GetInt64(1) != 0;
		find.Reset();

		if (already_verified)
		{
			continue;
		}

		if (exists)
		{
			delete_chunks.Reset();
			CR_TRY(delete_chunks.BindBlob(1, HashBlob(content.Id)));
			CR_TRY(delete_chunks.Run());

			update.Reset();
			CR_TRY(update.BindAll(HashBlob(content.Id), content.Size, static_cast<uint64>(content.Chunks.Size())));
			CR_TRY(update.Run());
		}
		else
		{
			insert.Reset();
			CR_TRY(insert.BindAll(HashBlob(content.Id), content.Size, static_cast<uint64>(content.Chunks.Size())));
			CR_TRY(insert.Run());
		}

		if (content.Chunks.Size() > 1)
		{
			for (size_t index = 0; index < content.Chunks.Size(); ++index)
			{
				const ContentChunk& chunk = content.Chunks[index];
				insert_chunk.Reset();
				CR_TRY(insert_chunk.BindAll(HashBlob(content.Id), index, HashBlob(chunk.Hash), chunk.Offset, chunk.Size));
				CR_TRY(insert_chunk.Run());
			}
		}
	}

	CR_TRY(transaction.Commit());

	return {};
}

DepotResult<> Depot::RecordStagedChunks(Span<const DepotChunk> chunks, uint64 time)
{
	for (const DepotChunk& chunk : chunks)
	{
		if (chunk.Size > ChunkStore::kMaxChunkSize)
		{
			return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The chunk {} is {} bytes, too large", chunk.Hash, chunk.Size);
		}
	}

	DatabasePool::WriterAccess writer = mPool.AcquireWriter();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(writer.Get()));

	{
		CR_TRY_ASSIGN(
			Statement insert,
			writer->Prepare("INSERT OR IGNORE INTO Chunks (Hash, Size, StoredSize, Codec, Location, StagedTime) "
			                "VALUES (?1, ?2, ?3, ?4, ?5, ?6)"));

		for (const DepotChunk& chunk : chunks)
		{
			insert.Reset();
			CR_TRY(insert.BindAll(
				HashBlob(chunk.Hash),
				chunk.Size,
				chunk.StoredSize,
				static_cast<uint32>(chunk.Codec),
				static_cast<uint32>(chunk.Location),
				time));
			CR_TRY(insert.Run());
		}
	}

	CR_TRY(transaction.Commit());

	return {};
}

DepotResult<> Depot::FindMissingChunks(Span<const ContentHash> hashes, Array<ContentHash>& out_missing)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(Statement statement, reader->Prepare("SELECT 1 FROM Chunks WHERE Hash = ?1"));

	for (const ContentHash& hash : hashes)
	{
		statement.Reset();
		CR_TRY(statement.BindBlob(1, HashBlob(hash)));
		CR_TRY_ASSIGN(const bool found, statement.Step());

		if (!found)
		{
			out_missing.PushBack(hash);
		}
	}

	return {};
}

DepotResult<> Depot::FindKnownContents(Span<const ContentHash> ids, Array<ContentHash>& out_known)
{
	DatabasePool::ReaderAccess reader = mPool.AcquireReader();
	CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(reader.Get()));

	for (const ContentHash& id : ids)
	{
		CR_TRY_ASSIGN(const Optional<ContentRow> row, statements.Find(id));

		if (!row.HasValue() || !row->bVerified)
		{
			continue;
		}

		CR_TRY_ASSIGN(const bool complete, statements.HasEveryChunk(id));

		if (complete)
		{
			out_known.PushBack(id);
		}
	}

	return {};
}

DepotResult<> Depot::ForEachChunkList(Span<const ContentHash> ids, DepotChunkListCallback on_content)
{
	Array<ChunkedContent> page;
	size_t next = 0;

	while (next < ids.Size())
	{
		page.Clear();
		size_t num_chunks = 0;

		{
			DatabasePool::ReaderAccess reader = mPool.AcquireReader();
			CR_TRY_ASSIGN(ContentStatements statements, ContentStatements::Prepare(reader.Get()));

			while (next < ids.Size() && num_chunks < kListPageSize)
			{
				ChunkedContent& content = page.EmplaceBack();
				CR_TRY(statements.ReadChunkList(ids[next], content));
				num_chunks += content.Chunks.Size();
				++next;
			}
		}

		for (const ChunkedContent& content : page)
		{
			CR_TRY(on_content(content));
		}
	}

	return {};
}

} // namespace CR

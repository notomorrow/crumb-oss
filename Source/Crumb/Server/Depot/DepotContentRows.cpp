// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Depot/DepotContentRows.hpp>

#include <Core/Format.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR::DepotDetail {

namespace {

constexpr StringView kContentChunkHashes = "SELECT Chunk FROM ContentChunks WHERE Content = ?1 UNION ALL SELECT ?1";

} // namespace

DepotResult<> ValidateChunkedContent(const ChunkedContentView& content)
{
	if (content.Chunks.IsEmpty())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "The content {} has no chunks", content.Id);
	}

	uint64 offset = 0;

	for (const ContentChunk& chunk : content.Chunks)
	{
		if (chunk.Offset != offset || chunk.Size > ChunkStore::kMaxChunkSize)
		{
			return CR_MAKE_DEPOT_ERROR(
				InvalidArgument,
				"The content {} has a chunk at {} of {} bytes where one at {} was expected",
				content.Id,
				chunk.Offset,
				chunk.Size,
				offset);
		}

		offset += chunk.Size;
	}

	if (offset != content.Size)
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"The chunks of content {} add up to {} bytes where it has {}",
			content.Id,
			offset,
			content.Size);
	}

	if (content.Chunks.Size() == 1 && content.Chunks[0].Hash != content.Id)
	{
		return CR_MAKE_DEPOT_ERROR(
			InvalidArgument,
			"The content {} has one chunk, {}, whose hash should be its id",
			content.Id,
			content.Chunks[0].Hash);
	}

	if (content.Chunks.Size() > 1 && content.Id.IsZero())
	{
		return CR_MAKE_DEPOT_ERROR(InvalidArgument, "A content has the zero id");
	}

	return {};
}

DepotResult<> ValidateChunkedContent(const ChunkedContent& content)
{
	ChunkedContentView view;
	view.Id = content.Id;
	view.Size = content.Size;
	view.Chunks = Span<const ContentChunk>(content.Chunks.Data(), content.Chunks.Size());

	return ValidateChunkedContent(view);
}

DepotResult<> InsertContents(Database& writer, Span<const ChunkedContentView> contents)
{
	CR_TRY_ASSIGN(Statement find_content, writer.Prepare("SELECT Size, Verified FROM Contents WHERE Id = ?1"));
	CR_TRY_ASSIGN(Statement has_chunk, writer.Prepare("SELECT 1 FROM Chunks WHERE Hash = ?1 AND Size = ?2"));
	CR_TRY_ASSIGN(
		Statement insert,
		writer.Prepare("INSERT INTO Contents (Id, Size, NumChunks, Verified) VALUES (?1, ?2, ?3, ?4)"));
	CR_TRY_ASSIGN(
		Statement update,
		writer.Prepare("UPDATE Contents SET Size = ?2, NumChunks = ?3, Verified = ?4 WHERE Id = ?1 AND Verified = 0"));
	CR_TRY_ASSIGN(Statement delete_chunks, writer.Prepare("DELETE FROM ContentChunks WHERE Content = ?1"));
	CR_TRY_ASSIGN(
		Statement insert_chunk,
		writer.Prepare("INSERT INTO ContentChunks (Content, Idx, Chunk, Offset, Size) VALUES (?1, ?2, ?3, ?4, ?5)"));

	for (const ChunkedContentView& content : contents)
	{
		find_content.Reset();
		CR_TRY(find_content.BindBlob(1, HashBlob(content.Id)));
		CR_TRY_ASSIGN(const bool exists, find_content.Step());
		const uint64 existing_size = exists ? find_content.GetUInt64(0) : 0;
		const bool existing_verified = exists && find_content.GetInt64(1) != 0;
		find_content.Reset();

		if (exists && existing_verified)
		{
			if (existing_size != content.Size)
			{
				return CR_MAKE_DEPOT_ERROR(
					InvalidArgument,
					"The content {} is recorded with {} bytes, not {}",
					content.Id,
					existing_size,
					content.Size);
			}

			continue;
		}

		bool verified = false;

		if (content.Chunks.Size() == 1)
		{
			has_chunk.Reset();
			CR_TRY(has_chunk.BindAll(HashBlob(content.Id), content.Size));
			CR_TRY_ASSIGN(verified, has_chunk.Step());
			has_chunk.Reset();
		}

		if (exists)
		{
			delete_chunks.Reset();
			CR_TRY(delete_chunks.BindBlob(1, HashBlob(content.Id)));
			CR_TRY(delete_chunks.Run());

			update.Reset();
			CR_TRY(update.BindAll(
				HashBlob(content.Id),
				content.Size,
				static_cast<uint64>(content.Chunks.Size()),
				verified ? 1 : 0));
			CR_TRY(update.Run());
		}
		else
		{
			insert.Reset();
			CR_TRY(insert.BindAll(
				HashBlob(content.Id),
				content.Size,
				static_cast<uint64>(content.Chunks.Size()),
				verified ? 1 : 0));
			CR_TRY(insert.Run());
		}

		if (content.Chunks.Size() == 1)
		{
			continue;
		}

		for (size_t index = 0; index < content.Chunks.Size(); ++index)
		{
			const ContentChunk& chunk = content.Chunks[index];
			insert_chunk.Reset();
			CR_TRY(insert_chunk.BindAll(HashBlob(content.Id), index, HashBlob(chunk.Hash), chunk.Offset, chunk.Size));
			CR_TRY(insert_chunk.Run());
		}
	}

	return {};
}

DepotResult<ContentStatements> ContentStatements::Prepare(Database& database)
{
	ContentStatements statements;
	CR_TRY_ASSIGN(statements.mFindContent, database.Prepare("SELECT Size, NumChunks, Verified FROM Contents WHERE Id = ?1"));
	CR_TRY_ASSIGN(
		statements.mCountMissing,
		database.Prepare("SELECT COUNT(*) FROM ContentChunks cc WHERE cc.Content = ?1 "
		                 "AND NOT EXISTS (SELECT 1 FROM Chunks c WHERE c.Hash = cc.Chunk AND c.Size = cc.Size)"));
	CR_TRY_ASSIGN(statements.mHasChunk, database.Prepare("SELECT 1 FROM Chunks WHERE Hash = ?1 AND Size = ?2"));
	CR_TRY_ASSIGN(
		statements.mReadChunks,
		database.Prepare("SELECT Chunk, Offset, Size FROM ContentChunks WHERE Content = ?1 ORDER BY Idx"));

	return statements;
}

DepotResult<Optional<ContentRow>> ContentStatements::Find(const ContentHash& id)
{
	mFindContent.Reset();
	CR_TRY(mFindContent.BindBlob(1, HashBlob(id)));
	CR_TRY_ASSIGN(const bool found, mFindContent.Step());
	Optional<ContentRow> row;

	if (found)
	{
		row = ContentRow{mFindContent.GetUInt64(0), mFindContent.GetUInt64(1), mFindContent.GetInt64(2) != 0};
	}

	mFindContent.Reset();

	return row;
}

DepotResult<bool> ContentStatements::HasEveryChunk(const ContentHash& id)
{
	mFindContent.Reset();
	CR_TRY(mFindContent.BindBlob(1, HashBlob(id)));
	CR_TRY_ASSIGN(const bool found, mFindContent.Step());
	const uint64 size = found ? mFindContent.GetUInt64(0) : 0;
	const int64 num_chunks = found ? mFindContent.GetInt64(1) : 0;
	mFindContent.Reset();

	if (!found)
	{
		return false;
	}

	if (num_chunks == 1)
	{
		mHasChunk.Reset();
		CR_TRY(mHasChunk.BindAll(HashBlob(id), size));
		CR_TRY_ASSIGN(const bool has_chunk, mHasChunk.Step());
		mHasChunk.Reset();

		return has_chunk;
	}

	mCountMissing.Reset();
	CR_TRY(mCountMissing.BindBlob(1, HashBlob(id)));
	CR_TRY(mCountMissing.Step());
	const int64 missing = mCountMissing.GetInt64(0);
	mCountMissing.Reset();

	return missing == 0;
}

DepotResult<> ContentStatements::ReadChunkList(const ContentHash& id, ChunkedContent& out_content)
{
	mFindContent.Reset();
	CR_TRY(mFindContent.BindBlob(1, HashBlob(id)));
	CR_TRY_ASSIGN(const bool found, mFindContent.Step());

	if (!found)
	{
		return CR_MAKE_DEPOT_ERROR(NotFound, "The content {} is not recorded", id);
	}

	out_content.Id = id;
	out_content.Size = mFindContent.GetUInt64(0);
	const int64 num_chunks = mFindContent.GetInt64(1);
	mFindContent.Reset();
	out_content.Chunks.Clear();

	if (num_chunks == 1)
	{
		out_content.Chunks.PushBack(ContentChunk{id, 0, static_cast<uint32>(out_content.Size)});

		return {};
	}

	out_content.Chunks.Reserve(static_cast<size_t>(num_chunks));
	mReadChunks.Reset();
	CR_TRY(mReadChunks.BindBlob(1, HashBlob(id)));

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, mReadChunks.Step());

		if (!has_row)
		{
			break;
		}

		ContentChunk& chunk = out_content.Chunks.EmplaceBack();
		chunk.Hash = ReadHashBlob(mReadChunks, 0);
		chunk.Offset = mReadChunks.GetUInt64(1);
		chunk.Size = static_cast<uint32>(mReadChunks.GetUInt64(2));
	}

	mReadChunks.Reset();

	return {};
}

DepotResult<ChunkStagingStatements> ChunkStagingStatements::Prepare(Database& writer)
{
	ChunkStagingStatements statements;
	CR_TRY_ASSIGN(
		statements.mTouch,
		writer.Prepare(Format("UPDATE Chunks SET StagedTime = ?2 WHERE StagedTime IS NOT NULL AND StagedTime < ?2 "
		                      "AND Hash IN ({})",
		                      kContentChunkHashes)
		                   .View()));
	CR_TRY_ASSIGN(
		statements.mMakePermanent,
		writer.Prepare(Format("UPDATE Chunks SET StagedTime = NULL WHERE StagedTime IS NOT NULL AND Hash IN ({})", kContentChunkHashes)
		                   .View()));

	return statements;
}

DepotResult<> ChunkStagingStatements::Touch(const ContentHash& id, uint64 time)
{
	mTouch.Reset();
	CR_TRY(mTouch.BindAll(HashBlob(id), time));
	CR_TRY(mTouch.Run());

	return {};
}

DepotResult<> ChunkStagingStatements::MakePermanent(const ContentHash& id)
{
	mMakePermanent.Reset();
	CR_TRY(mMakePermanent.BindBlob(1, HashBlob(id)));
	CR_TRY(mMakePermanent.Run());

	return {};
}

} // namespace CR::DepotDetail

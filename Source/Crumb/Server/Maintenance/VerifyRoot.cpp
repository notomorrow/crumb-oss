// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Maintenance/VerifyRoot.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

namespace {

void ReportIssue(const VerifyIssueCallback& on_issue, EVerifyIssueKind kind, String target, String detail)
{
	if (on_issue)
	{
		VerifyIssue issue;
		issue.Kind = kind;
		issue.Target = std::move(target);
		issue.Detail = std::move(detail);
		on_issue(issue);
	}
}

Result<uint64> CheckDatabaseIntegrity(Depot& depot, const VerifyIssueCallback& on_issue)
{
	uint64 issues = 0;
	DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
	CR_TRY_ASSIGN(Statement statement, reader->Prepare("PRAGMA integrity_check"));

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, statement.Step());

		if (!has_row)
		{
			break;
		}

		const StringView line = statement.GetText(0);

		if (line != "ok")
		{
			++issues;
			ReportIssue(on_issue, EVerifyIssueKind::Database, String(Depot::kDatabaseName), String(line));
		}
	}

	return issues;
}

Result<bool> VerifyContent(
	ChunkStore& store,
	const HashSet<ContentHash>& valid_chunks,
	const HashSet<ContentHash>& bad_chunks,
	HashMap<ContentHash, Optional<uint64>>& chunk_meta_cache,
	const ContentHash& content_id,
	Statement& find_content,
	Statement& read_chunks,
	Statement& find_chunk,
	const VerifyIssueCallback& on_issue)
{
	const String content_text = content_id.ToString();
	find_content.Reset();
	CR_TRY(find_content.BindBlob(1, DepotDetail::HashBlob(content_id)));
	CR_TRY_ASSIGN(const bool exists, find_content.Step());

	if (!exists)
	{
		ReportIssue(
			on_issue,
			EVerifyIssueKind::MissingContent,
			content_text,
			String("Referenced by a revision or shelf, but missing from Contents"));

		return false;
	}

	const uint64 content_size = find_content.GetUInt64(0);
	const int64 num_chunks = find_content.GetInt64(1);
	const bool verified = find_content.GetInt64(2) != 0;
	find_content.Reset();

	bool ok = true;

	if (!verified)
	{
		ok = false;
		ReportIssue(
			on_issue,
			EVerifyIssueKind::UnverifiedContent,
			content_text,
			String("Referenced content is not marked verified"));
	}

	if (num_chunks < 1)
	{
		ReportIssue(
			on_issue,
			EVerifyIssueKind::IncompleteContent,
			content_text,
			Format("Content records {} chunks, expected at least 1", num_chunks));

		return false;
	}

	Array<ContentChunk> chunks;

	if (num_chunks == 1)
	{
		if (content_size > ChunkStore::kMaxChunkSize)
		{
			ReportIssue(
				on_issue,
				EVerifyIssueKind::IncompleteContent,
				content_text,
				Format("Single-chunk content size {} exceeds maximum chunk size", content_size));

			return false;
		}

		chunks.PushBack(ContentChunk{content_id, 0, static_cast<uint32>(content_size)});
	}
	else
	{
		read_chunks.Reset();
		CR_TRY(read_chunks.BindBlob(1, DepotDetail::HashBlob(content_id)));
		int64 expected_idx = 0;
		uint64 expected_offset = 0;

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, read_chunks.Step());

			if (!has_row)
			{
				break;
			}

			const int64 idx = read_chunks.GetInt64(0);
			const ContentHash hash = DepotDetail::ReadHashBlob(read_chunks, 1);
			const uint64 offset = read_chunks.GetUInt64(2);
			const uint64 size = read_chunks.GetUInt64(3);

			if (idx != expected_idx || offset != expected_offset || size > ChunkStore::kMaxChunkSize)
			{
				ok = false;
				ReportIssue(
					on_issue,
					EVerifyIssueKind::IncompleteContent,
					content_text,
					Format(
						"Chunk list entry {} has offset {} and size {}, expected index {} at offset {}",
						idx,
						offset,
						size,
						expected_idx,
						expected_offset));
				break;
			}

			chunks.PushBack(ContentChunk{hash, offset, static_cast<uint32>(size)});
			++expected_idx;
			expected_offset += size;
		}

		read_chunks.Reset();

		if (ok && (expected_idx != num_chunks || expected_offset != content_size))
		{
			ok = false;
			ReportIssue(
				on_issue,
				EVerifyIssueKind::IncompleteContent,
				content_text,
				Format(
					"Chunk list has {} entries totaling {} bytes, expected {} entries totaling {} bytes",
					expected_idx,
					expected_offset,
					num_chunks,
					content_size));
		}
	}

	for (const ContentChunk& chunk : chunks)
	{
		Optional<uint64> meta_size;

		if (const auto cached = chunk_meta_cache.Find(chunk.Hash); cached != chunk_meta_cache.end())
		{
			meta_size = cached->Value;
		}
		else
		{
			find_chunk.Reset();
			CR_TRY(find_chunk.BindBlob(1, DepotDetail::HashBlob(chunk.Hash)));
			CR_TRY_ASSIGN(const bool has_meta, find_chunk.Step());

			if (has_meta)
			{
				meta_size = find_chunk.GetUInt64(0);
			}

			find_chunk.Reset();
			chunk_meta_cache.Insert(chunk.Hash, meta_size);
		}

		if (!meta_size.HasValue())
		{
			ok = false;
			ReportIssue(
				on_issue,
				EVerifyIssueKind::MissingChunk,
				content_text,
				Format("Chunk {} is missing from Chunks metadata", chunk.Hash));
		}
		else if (*meta_size != chunk.Size)
		{
			ok = false;
			ReportIssue(
				on_issue,
				EVerifyIssueKind::IncompleteContent,
				content_text,
				Format("Chunk {} has metadata size {}, expected {}", chunk.Hash, *meta_size, chunk.Size));
		}

		if (bad_chunks.Contains(chunk.Hash))
		{
			ok = false;
			ReportIssue(
				on_issue,
				EVerifyIssueKind::MissingChunk,
				content_text,
				Format("Chunk {} is damaged in the chunk store", chunk.Hash));

			continue;
		}

		if (valid_chunks.Contains(chunk.Hash))
		{
			continue;
		}

		CR_TRY_ASSIGN(const bool in_store, store.Has(chunk.Hash));

		if (!in_store)
		{
			ok = false;
			ReportIssue(
				on_issue,
				EVerifyIssueKind::MissingChunk,
				content_text,
				Format("Chunk {} is missing from the chunk store", chunk.Hash));
		}
	}

	return ok;
}

} // namespace

Result<VerifyStats> VerifyServerRoot(Depot& depot, ChunkStore& store, VerifyIssueCallback on_issue, TaskSystem* tasks)
{
	VerifyStats stats;
	CR_TRY_ASSIGN(stats.DatabaseIssues, CheckDatabaseIntegrity(depot, on_issue));

	HashSet<ContentHash> valid_chunks;
	HashSet<ContentHash> bad_chunks;
	CR_TRY_ASSIGN(
		const ChunkStoreVerifyStats store_stats,
		store.Verify(
			[&](const StoredChunkInfo& chunk, const Error& error) {
				bad_chunks.Insert(chunk.Hash);
				ReportIssue(
					on_issue,
					EVerifyIssueKind::BadChunk,
					chunk.Hash.ToString(),
					Format(
						"{} chunk failed verification: {}",
						chunk.Location == EChunkLocation::Small ? "Small" : "Loose",
						error.Message()));
			},
			tasks,
			[&](const ContentHash& hash) { valid_chunks.Insert(hash); }));

	stats.ChunksVerified = store_stats.NumChunks;
	stats.StoredBytes = store_stats.StoredBytes;
	stats.BadChunks = store_stats.NumBad;

	Array<ContentHash> referenced_contents;

	{
		DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
		CR_TRY_ASSIGN(
			Statement list_contents,
			reader->Prepare("SELECT DISTINCT Content FROM Revisions WHERE Content IS NOT NULL "
			                "UNION "
			                "SELECT DISTINCT Content FROM ShelvedFiles WHERE Content IS NOT NULL"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, list_contents.Step());

			if (!has_row)
			{
				break;
			}

			referenced_contents.PushBack(DepotDetail::ReadHashBlob(list_contents, 0));
		}
	}

	stats.ContentsChecked = referenced_contents.Size();

	if (!referenced_contents.IsEmpty())
	{
		DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
		CR_TRY_ASSIGN(Statement find_content, reader->Prepare("SELECT Size, NumChunks, Verified FROM Contents WHERE Id = ?1"));
		CR_TRY_ASSIGN(
			Statement read_chunks,
			reader->Prepare("SELECT Idx, Chunk, Offset, Size FROM ContentChunks WHERE Content = ?1 ORDER BY Idx"));
		CR_TRY_ASSIGN(Statement find_chunk, reader->Prepare("SELECT Size FROM Chunks WHERE Hash = ?1"));
		HashMap<ContentHash, Optional<uint64>> chunk_meta_cache;

		for (const ContentHash& content_id : referenced_contents)
		{
			CR_TRY_ASSIGN(
				const bool ok,
				VerifyContent(
					store,
					valid_chunks,
					bad_chunks,
					chunk_meta_cache,
					content_id,
					find_content,
					read_chunks,
					find_chunk,
					on_issue));

			if (!ok)
			{
				++stats.BrokenContents;
			}
		}
	}

	return stats;
}

Result<VerifyStats> VerifyServerRoot(StringView root, VerifyIssueCallback on_issue, TaskSystem* tasks)
{
	Depot depot;
	CR_TRY(depot.Open(root, 1));

	ChunkStore store;
	CR_TRY(store.Open(GetServerChunksFolder(root).View(), 1));

	Result<VerifyStats> stats = VerifyServerRoot(depot, store, on_issue, tasks);
	store.Close();
	depot.Close();

	return stats;
}

} // namespace CR

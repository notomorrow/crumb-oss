// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Maintenance/GarbageCollect.hpp>

#include <Core/Containers/Array.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

namespace {

constexpr StringView kPrunedKeepHeadCte =
	"WITH keep_head_files AS ("
	"SELECT f.Id AS File, r.KeepHead AS KeepHead "
	"FROM Files f JOIN Revisions r ON r.File = f.Id AND r.Change = f.HeadChange "
	"WHERE r.KeepHead > 0), "
	"ranked_revs AS ("
	"SELECT r.File, r.Change, k.KeepHead, "
	"ROW_NUMBER() OVER (PARTITION BY r.File ORDER BY r.Change DESC) AS rn "
	"FROM Revisions r JOIN keep_head_files k ON k.File = r.File "
	"WHERE r.Content IS NOT NULL), "
	"pruned_revs AS (SELECT File, Change FROM ranked_revs WHERE rn > KeepHead) ";

Result<GarbageCollectStats> PreviewGarbageCollection(Depot& depot, uint64 now, uint64 cutoff)
{
	GarbageCollectStats stats;
	stats.bPreview = true;

	DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));

	{
		CR_TRY_ASSIGN(
			Statement stmt,
			reader->Prepare(Format("{}SELECT COUNT(*) FROM pruned_revs", kPrunedKeepHeadCte).View()));
		CR_TRY(stmt.Step());
		stats.PrunedRevisions = stmt.GetUInt64(0);
	}

	{
		CR_TRY_ASSIGN(Statement stmt, reader->Prepare("SELECT COUNT(*) FROM SubmitPlans WHERE CreatedTime < ?1"));
		CR_TRY(stmt.BindUInt64(1, cutoff));
		CR_TRY(stmt.Step());
		stats.RemovedStalePlans = stmt.GetUInt64(0);
	}

	{
		CR_TRY_ASSIGN(Statement stmt, reader->Prepare("SELECT COUNT(*) FROM Tokens WHERE ExpiryTime <= ?1"));
		CR_TRY(stmt.BindUInt64(1, now));
		CR_TRY(stmt.Step());
		stats.RemovedExpiredTokens = stmt.GetUInt64(0);
	}

	{
		const String sql = Format(
			"{}, live_contents AS ("
			"SELECT r.Content AS Id FROM Revisions r "
			"WHERE r.Content IS NOT NULL AND NOT EXISTS ("
			"SELECT 1 FROM pruned_revs p WHERE p.File = r.File AND p.Change = r.Change) "
			"UNION "
			"SELECT Content AS Id FROM ShelvedFiles WHERE Content IS NOT NULL "
			"UNION "
			"SELECT spf.Content AS Id FROM SubmitPlanFiles spf "
			"JOIN SubmitPlans sp ON sp.Key = spf.Plan "
			"WHERE sp.CreatedTime >= ?1 AND spf.Content IS NOT NULL), "
			"live_chunks AS ("
			"SELECT c.Id AS Hash FROM Contents c JOIN live_contents lc ON lc.Id = c.Id WHERE c.NumChunks = 1 "
			"UNION "
			"SELECT cc.Chunk AS Hash FROM ContentChunks cc JOIN live_contents lc ON lc.Id = cc.Content) "
			"SELECT "
			"(SELECT COUNT(*) FROM Contents WHERE Id NOT IN (SELECT Id FROM live_contents)), "
			"(SELECT COUNT(*) FROM Contents WHERE Id IN (SELECT Id FROM live_contents)), "
			"(SELECT COUNT(*) FROM Chunks WHERE Hash NOT IN (SELECT Hash FROM live_chunks) "
			"AND (StagedTime IS NULL OR StagedTime < ?1)), "
			"(SELECT COALESCE(SUM(StoredSize), 0) FROM Chunks WHERE Hash NOT IN (SELECT Hash FROM live_chunks) "
			"AND (StagedTime IS NULL OR StagedTime < ?1)), "
			"(SELECT COUNT(*) FROM Chunks WHERE Hash IN (SELECT Hash FROM live_chunks) "
			"OR (StagedTime IS NOT NULL AND StagedTime >= ?1))",
			kPrunedKeepHeadCte);

		CR_TRY_ASSIGN(Statement stmt, reader->Prepare(sql.View()));
		CR_TRY(stmt.BindUInt64(1, cutoff));
		CR_TRY(stmt.Step());
		stats.RemovedContents = stmt.GetUInt64(0);
		stats.LiveContents = stmt.GetUInt64(1);
		stats.RemovedChunks = stmt.GetUInt64(2);
		stats.ReclaimedBytes = stmt.GetUInt64(3);
		stats.LiveChunks = stmt.GetUInt64(4);
	}

	return stats;
}

} // namespace

Result<GarbageCollectStats> RunGarbageCollection(Depot& depot, ChunkStore& store, const GarbageCollectOptions& options)
{
	const uint64 now = options.Now.HasValue() ? *options.Now : Depot::NowSeconds();
	const uint64 cutoff = now > options.StagedGraceSeconds ? now - options.StagedGraceSeconds : 0;

	if (options.bPreview)
	{
		return PreviewGarbageCollection(depot, now, cutoff);
	}

	GarbageCollectStats stats;
	stats.bPreview = false;
	Array<ContentHash> dead_chunks;

	{
		DatabasePool::WriterAccess writer = depot.GetPool().AcquireWriter();
		Database& db = writer.Get();
		CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(db));

		{
			const String prune_sql = Format(
				"{}UPDATE Revisions SET Content = NULL "
				"WHERE Content IS NOT NULL AND EXISTS ("
				"SELECT 1 FROM pruned_revs p WHERE p.File = Revisions.File AND p.Change = Revisions.Change)",
				kPrunedKeepHeadCte);
			CR_TRY_ASSIGN(Statement prune, db.Prepare(prune_sql.View()));
			CR_TRY(prune.Run());
			stats.PrunedRevisions = static_cast<uint64>(db.GetNumChanges());
		}

		{
			CR_TRY_ASSIGN(Statement stale_plans, db.Prepare("DELETE FROM SubmitPlans WHERE CreatedTime < ?1"));
			CR_TRY(stale_plans.BindUInt64(1, cutoff));
			CR_TRY(stale_plans.Run());
			stats.RemovedStalePlans = static_cast<uint64>(db.GetNumChanges());
		}

		{
			CR_TRY(db.Execute(
				"CREATE TEMP TABLE IF NOT EXISTS gc_live_contents (Id BLOB PRIMARY KEY) WITHOUT ROWID;"
				"DELETE FROM gc_live_contents;"
				"INSERT OR IGNORE INTO gc_live_contents (Id) "
				"SELECT Content FROM Revisions WHERE Content IS NOT NULL "
				"UNION "
				"SELECT Content FROM ShelvedFiles WHERE Content IS NOT NULL "
				"UNION "
				"SELECT Content FROM SubmitPlanFiles WHERE Content IS NOT NULL;"));

			CR_TRY_ASSIGN(
				Statement delete_content_chunks,
				db.Prepare("DELETE FROM ContentChunks WHERE Content NOT IN (SELECT Id FROM gc_live_contents)"));
			CR_TRY(delete_content_chunks.Run());

			CR_TRY_ASSIGN(
				Statement delete_contents,
				db.Prepare("DELETE FROM Contents WHERE Id NOT IN (SELECT Id FROM gc_live_contents)"));
			CR_TRY(delete_contents.Run());
			stats.RemovedContents = static_cast<uint64>(db.GetNumChanges());

			CR_TRY(db.Execute("DROP TABLE IF EXISTS gc_live_contents;"));
		}

		{
			CR_TRY_ASSIGN(
				Statement find_dead,
				db.Prepare("WITH live_chunks AS ("
				           "SELECT Id AS Hash FROM Contents WHERE NumChunks = 1 "
				           "UNION "
				           "SELECT Chunk AS Hash FROM ContentChunks) "
				           "SELECT Hash, StoredSize FROM Chunks "
				           "WHERE Hash NOT IN (SELECT Hash FROM live_chunks) "
				           "AND (StagedTime IS NULL OR StagedTime < ?1)"));
			CR_TRY(find_dead.BindUInt64(1, cutoff));

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, find_dead.Step());

				if (!has_row)
				{
					break;
				}

				dead_chunks.PushBack(DepotDetail::ReadHashBlob(find_dead, 0));
				stats.ReclaimedBytes += find_dead.GetUInt64(1);
			}
		}

		if (!dead_chunks.IsEmpty())
		{
			CR_TRY_ASSIGN(Statement delete_chunk, db.Prepare("DELETE FROM Chunks WHERE Hash = ?1"));

			for (const ContentHash& hash : dead_chunks)
			{
				delete_chunk.Reset();
				CR_TRY(delete_chunk.BindBlob(1, DepotDetail::HashBlob(hash)));
				CR_TRY(delete_chunk.Run());
			}

			stats.RemovedChunks = dead_chunks.Size();
		}

		{
			CR_TRY_ASSIGN(Statement expired, db.Prepare("DELETE FROM Tokens WHERE ExpiryTime <= ?1"));
			CR_TRY(expired.BindUInt64(1, now));
			CR_TRY(expired.Run());
			stats.RemovedExpiredTokens = static_cast<uint64>(db.GetNumChanges());
		}

		{
			CR_TRY_ASSIGN(Statement counts, db.Prepare("SELECT (SELECT COUNT(*) FROM Contents), (SELECT COUNT(*) FROM Chunks)"));
			CR_TRY(counts.Step());
			stats.LiveContents = counts.GetUInt64(0);
			stats.LiveChunks = counts.GetUInt64(1);
		}

		CR_TRY(transaction.Commit());
	}

	if (!dead_chunks.IsEmpty())
	{
		Array<ContentHash> still_absent;
		CR_TRY(depot.FindMissingChunks(dead_chunks, still_absent));
		CR_TRY(store.RemoveMany(Span<const ContentHash>(still_absent.Data(), still_absent.Size())));
	}

	CR_TRY_ASSIGN(stats.RemovedTempFiles, store.RemoveStaleTemporaryFiles());

	return stats;
}

Result<GarbageCollectStats> RunGarbageCollection(StringView root, const GarbageCollectOptions& options)
{
	Depot depot;
	CR_TRY(depot.Open(root, 1));

	ChunkStore store;
	CR_TRY(store.Open(GetServerChunksFolder(root).View(), 1));

	Result<GarbageCollectStats> stats = RunGarbageCollection(depot, store, options);
	store.Close();
	depot.Close();

	return stats;
}

} // namespace CR

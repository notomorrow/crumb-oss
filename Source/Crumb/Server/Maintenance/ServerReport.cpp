// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Maintenance/ServerReport.hpp>

#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

namespace CR {

Result<ServerReport> GenerateServerReport(Depot& depot, const ServerReportOptions& options)
{
	const uint64 now = options.Now.HasValue() ? *options.Now : Depot::NowSeconds();
	const uint64 shelf_cutoff =
		options.OldShelfSeconds == 0 ? ~uint64(0) : (now >= options.OldShelfSeconds ? now - options.OldShelfSeconds : 0);
	const uint64 lock_cutoff =
		options.LongLockSeconds == 0 ? ~uint64(0) : (now >= options.LongLockSeconds ? now - options.LongLockSeconds : 0);

	ServerReport report;
	report.ServerId = depot.GetServerId();
	report.GeneratedTime = now;

	DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
	Database& db = reader.Get();
	CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(db));

	{
		CR_TRY_ASSIGN(
			Statement summary,
			db.Prepare("SELECT "
			           "(SELECT NextChange - 1 FROM Server WHERE Key = 1), "
			           "(SELECT COUNT(*) FROM Depots), "
			           "(SELECT COUNT(*) FROM Streams), "
			           "(SELECT COUNT(*) FROM Users), "
			           "(SELECT COUNT(*) FROM Users WHERE State = 0), "
			           "(SELECT COUNT(*) FROM Workspaces), "
			           "(SELECT COUNT(*) FROM Contents), "
			           "(SELECT COALESCE(SUM(Size), 0) FROM Contents), "
			           "(SELECT COUNT(*) FROM Chunks), "
			           "(SELECT COALESCE(SUM(Size), 0) FROM Chunks), "
			           "(SELECT COALESCE(SUM(StoredSize), 0) FROM Chunks), "
			           "(SELECT COUNT(*) FROM Chunks WHERE StagedTime IS NOT NULL), "
			           "(SELECT COALESCE(SUM(StoredSize), 0) FROM Chunks WHERE StagedTime IS NOT NULL), "
			           "(SELECT COUNT(*) FROM Shelves), "
			           "(SELECT COUNT(*) FROM Locks)"));
		CR_TRY(summary.Step());
		report.LatestChange = summary.GetId<ChangeId>(0);
		report.NumDepots = summary.GetUInt64(1);
		report.NumStreams = summary.GetUInt64(2);
		report.NumUsers = summary.GetUInt64(3);
		report.NumActiveUsers = summary.GetUInt64(4);
		report.NumWorkspaces = summary.GetUInt64(5);
		report.TotalContents = summary.GetUInt64(6);
		report.TotalContentBytes = summary.GetUInt64(7);
		report.TotalChunks = summary.GetUInt64(8);
		report.UncompressedChunkBytes = summary.GetUInt64(9);
		report.StoredChunkBytes = summary.GetUInt64(10);
		report.StagedChunks = summary.GetUInt64(11);
		report.StagedChunkBytes = summary.GetUInt64(12);
		report.TotalShelves = summary.GetUInt64(13);
		report.TotalLocks = summary.GetUInt64(14);
	}

	{
		CR_TRY_ASSIGN(
			Statement streams,
			db.Prepare("SELECT s.Id, '//' || d.Name || '/' || s.Name, s.State, "
			           "(SELECT COUNT(*) FROM Files f WHERE f.Stream = s.Id AND f.HeadAction NOT IN (2, 4)), "
			           "(SELECT COALESCE(SUM(r.Size), 0) FROM Files f "
			           " JOIN Revisions r ON r.File = f.Id AND r.Change = f.HeadChange "
			           " WHERE f.Stream = s.Id AND f.HeadAction NOT IN (2, 4) AND r.Content IS NOT NULL), "
			           "(SELECT COUNT(*) FROM Files f JOIN Revisions r ON r.File = f.Id WHERE f.Stream = s.Id), "
			           "(SELECT COUNT(*) FROM Files f JOIN Revisions r ON r.File = f.Id "
			           " WHERE f.Stream = s.Id AND r.Action NOT IN (2, 4) AND r.Content IS NULL), "
			           "(SELECT COALESCE(SUM(r.Size), 0) FROM Files f JOIN Revisions r ON r.File = f.Id "
			           " WHERE f.Stream = s.Id AND r.Content IS NOT NULL) "
			           "FROM Streams s JOIN Depots d ON d.Id = s.Depot "
			           "ORDER BY d.FoldedName, s.FoldedName"));

		CR_TRY_ASSIGN(
			Statement stream_unique,
			db.Prepare("SELECT COUNT(*), COALESCE(SUM(c.Size), 0) FROM Contents c "
			           "WHERE c.Id IN ("
			           "SELECT DISTINCT r.Content FROM Files f JOIN Revisions r ON r.File = f.Id "
			           "WHERE f.Stream = ?1 AND r.Content IS NOT NULL)"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, streams.Step());

			if (!has_row)
			{
				break;
			}

			const StreamId stream_id = streams.GetId<StreamId>(0);
			StreamSizeReport& entry = report.Streams.EmplaceBack();
			entry.StreamRoot = streams.GetText(1);
			entry.State = static_cast<EStreamState>(streams.GetInt64(2));
			entry.LiveFiles = streams.GetUInt64(3);
			entry.HeadBytes = streams.GetUInt64(4);
			entry.TotalRevisions = streams.GetUInt64(5);
			entry.PrunedRevisions = streams.GetUInt64(6);
			entry.RevisionBytes = streams.GetUInt64(7);

			stream_unique.Reset();
			CR_TRY(stream_unique.BindId(1, stream_id));
			CR_TRY(stream_unique.Step());
			entry.UniqueContents = stream_unique.GetUInt64(0);
			entry.UniqueBytes = stream_unique.GetUInt64(1);
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement types,
			db.Prepare("SELECT r.TypeBase, r.TypeFlags, r.KeepHead, "
			           "SUM(CASE WHEN r.Change = f.HeadChange AND f.HeadAction NOT IN (2, 4) THEN 1 ELSE 0 END), "
			           "COALESCE(SUM(CASE WHEN r.Change = f.HeadChange AND f.HeadAction NOT IN (2, 4) "
			           "AND r.Content IS NOT NULL THEN r.Size ELSE 0 END), 0), "
			           "COUNT(*), "
			           "COALESCE(SUM(CASE WHEN r.Content IS NOT NULL THEN r.Size ELSE 0 END), 0) "
			           "FROM Revisions r JOIN Files f ON f.Id = r.File "
			           "GROUP BY r.TypeBase, r.TypeFlags, r.KeepHead "
			           "ORDER BY SUM(CASE WHEN r.Content IS NOT NULL THEN r.Size ELSE 0 END) DESC, "
			           "r.TypeBase, r.TypeFlags, r.KeepHead"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, types.Step());

			if (!has_row)
			{
				break;
			}

			TypeSizeReport& entry = report.Types.EmplaceBack();
			entry.Type = DepotDetail::ReadFileType(types, 0);
			entry.LiveFiles = types.GetUInt64(3);
			entry.HeadBytes = types.GetUInt64(4);
			entry.TotalRevisions = types.GetUInt64(5);
			entry.RevisionBytes = types.GetUInt64(6);
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement shelves,
			db.Prepare("SELECT sh.PendingChange, '//' || d.Name || '/' || s.Name, u.Name, w.Name, "
			           "pc.Description, sh.Time, "
			           "(SELECT COUNT(*) FROM ShelvedFiles sf WHERE sf.PendingChange = sh.PendingChange), "
			           "(SELECT COALESCE(SUM(sf.Size), 0) FROM ShelvedFiles sf WHERE sf.PendingChange = sh.PendingChange) "
			           "FROM Shelves sh "
			           "JOIN PendingChanges pc ON pc.Id = sh.PendingChange "
			           "JOIN Workspaces w ON w.Id = pc.Workspace "
			           "JOIN Streams s ON s.Id = w.Stream "
			           "JOIN Depots d ON d.Id = s.Depot "
			           "JOIN Users u ON u.Id = sh.Owner "
			           "WHERE (?1 = 1 OR sh.Time <= ?2) "
			           "ORDER BY sh.Time ASC, sh.PendingChange ASC"));
		CR_TRY(shelves.BindAll(options.OldShelfSeconds == 0 ? int64(1) : int64(0), shelf_cutoff));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, shelves.Step());

			if (!has_row)
			{
				break;
			}

			OldShelfReport& entry = report.OldShelves.EmplaceBack();
			entry.Change = shelves.GetId<PendingChangeId>(0);
			entry.StreamRoot = shelves.GetText(1);
			entry.OwnerName = shelves.GetText(2);
			entry.WorkspaceName = shelves.GetText(3);
			entry.Description = shelves.GetText(4);
			entry.Time = shelves.GetUInt64(5);
			entry.AgeSeconds = now >= entry.Time ? now - entry.Time : 0;
			entry.NumFiles = shelves.GetUInt64(6);
			entry.TotalBytes = shelves.GetUInt64(7);
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement locks,
			db.Prepare("SELECT '//' || d.Name || '/' || s.Name || '/' || f.Path, w.Name, u.Name, l.Time "
			           "FROM Locks l "
			           "JOIN Files f ON f.Id = l.File "
			           "JOIN Streams s ON s.Id = f.Stream "
			           "JOIN Depots d ON d.Id = s.Depot "
			           "JOIN Workspaces w ON w.Id = l.Workspace "
			           "JOIN Users u ON u.Id = w.Owner "
			           "WHERE (?1 = 1 OR l.Time <= ?2) "
			           "ORDER BY l.Time ASC, f.FoldedPath ASC"));
		CR_TRY(locks.BindAll(options.LongLockSeconds == 0 ? int64(1) : int64(0), lock_cutoff));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, locks.Step());

			if (!has_row)
			{
				break;
			}

			LongLockReport& entry = report.LongLocks.EmplaceBack();
			entry.DepotPath = locks.GetText(0);
			entry.WorkspaceName = locks.GetText(1);
			entry.UserName = locks.GetText(2);
			entry.Time = locks.GetUInt64(3);
			entry.AgeSeconds = now >= entry.Time ? now - entry.Time : 0;
		}
	}

	return report;
}

Result<ServerReport> GenerateServerReport(StringView root, const ServerReportOptions& options)
{
	Depot depot;
	CR_TRY(depot.Open(root, 1));
	Result<ServerReport> report = GenerateServerReport(depot, options);
	depot.Close();

	return report;
}

} // namespace CR

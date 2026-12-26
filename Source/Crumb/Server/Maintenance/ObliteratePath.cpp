// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Maintenance/ObliteratePath.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Crumb/Common/Database/Transaction.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Server/Depot/Depot.hpp>

namespace CR {

namespace {

struct StreamRootEntry
{
	String Root;
	String FoldedRoot;
};

using StreamRootMap = HashMap<StreamId, StreamRootEntry>;

struct OpenedKey
{
	WorkspaceId Workspace = {};
	String FoldedPath;
};

struct ShelvedKey
{
	PendingChangeId Change = {};
	String FoldedPath;
};

Result<PathPattern> ResolveObliteratePattern(Depot& depot, const ObliterateOptions& options)
{
	if (options.Path.IsEmpty())
	{
		return CR_MAKE_ERROR("Obliterate needs a path or pattern");
	}

	CR_TRY_ASSIGN(PathPattern parsed, PathPattern::Parse(options.Path.View()));

	if (parsed.IsDepotPattern())
	{
		if (!options.Stream.IsEmpty())
		{
			return CR_MAKE_ERROR("Cannot pass -Stream with a depot path starting with //");
		}

		return parsed;
	}

	String stream_root;

	if (!options.Stream.IsEmpty())
	{
		CR_TRY_ASSIGN(const DepotStream stream, depot.FindStream(options.Stream.View()));
		stream_root = stream.Root;
	}
	else
	{
		CR_TRY_ASSIGN(const Array<DepotStream> streams, depot.ListStreams());

		if (streams.IsEmpty())
		{
			return CR_MAKE_ERROR("The server has no streams");
		}

		if (streams.Size() > 1)
		{
			return CR_MAKE_ERROR(
				"The server has {} streams; pass a depot path such as //Depot/Stream/{} or pass -Stream <stream>",
				streams.Size(),
				options.Path);
		}

		stream_root = streams[0].Root;
	}

	return PathPattern::Parse(Format("{}/{}", stream_root, options.Path).View());
}

Result<StreamRootMap> ReadStreamRoots(Database& db)
{
	StreamRootMap roots;
	CR_TRY_ASSIGN(
		Statement stmt,
		db.Prepare("SELECT s.Id, '//' || d.Name || '/' || s.Name "
		           "FROM Streams s JOIN Depots d ON d.Id = s.Depot"));

	while (true)
	{
		CR_TRY_ASSIGN(const bool has_row, stmt.Step());

		if (!has_row)
		{
			return roots;
		}

		const StreamId id = stmt.GetId<StreamId>(0);
		StreamRootEntry entry;
		entry.Root = String(stmt.GetText(1));
		entry.FoldedRoot = FoldPathCase(entry.Root.View());
		roots.Insert(id, std::move(entry));
	}
}

bool MatchesStreamPath(
	const PathPattern& pattern,
	const StreamRootMap& stream_roots,
	StreamId stream_id,
	StringView folded_stream_path)
{
	const auto it = stream_roots.Find(stream_id);

	if (it == stream_roots.end())
	{
		return false;
	}

	const String folded_depot = Format("{}/{}", it->Value.FoldedRoot, folded_stream_path);

	return pattern.MatchesFolded(folded_depot.View());
}

struct ObliteratePlan
{
	ObliterateResult Result;
	HashSet<FileId> MatchedFiles;
	Array<ChangeId> EmptyChanges;
	Array<OpenedKey> MatchedOpened;
	Array<ShelvedKey> MatchedShelved;
	Array<String> MatchedPlans;
};

Result<ObliteratePlan> ComputePlan(Database& db, const PathPattern& pattern, bool preview)
{
	ObliteratePlan plan;
	plan.Result.bPreview = preview;
	plan.Result.Pattern = String(pattern.View());

	CR_TRY_ASSIGN(const StreamRootMap stream_roots, ReadStreamRoots(db));

	{
		CR_TRY_ASSIGN(
			Statement files,
			db.Prepare("SELECT f.Id, f.Stream, f.Path, f.FoldedPath "
			           "FROM Files f ORDER BY f.Stream, f.FoldedPath"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, files.Step());

			if (!has_row)
			{
				break;
			}

			const FileId file_id = files.GetId<FileId>(0);
			const StreamId stream_id = files.GetId<StreamId>(1);
			const StringView path = files.GetText(2);
			const StringView folded_path = files.GetText(3);

			if (!MatchesStreamPath(pattern, stream_roots, stream_id, folded_path))
			{
				continue;
			}

			const auto root = stream_roots.Find(stream_id);
			ObliteratedFile entry;
			entry.File = file_id;
			entry.DepotPath = Format("{}/{}", root->Value.Root, path);
			plan.Result.Files.PushBack(std::move(entry));
			plan.MatchedFiles.Insert(file_id);
		}
	}

	if (!plan.MatchedFiles.IsEmpty())
	{
		HashSet<ChangeId> affected_changes;
		CR_TRY_ASSIGN(Statement file_changes, db.Prepare("SELECT Change FROM Revisions WHERE File = ?1"));

		for (ObliteratedFile& file : plan.Result.Files)
		{
			file_changes.Reset();
			CR_TRY(file_changes.BindId(1, file.File));
			uint64 num_revs = 0;

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, file_changes.Step());

				if (!has_row)
				{
					break;
				}

				++num_revs;
				affected_changes.Insert(file_changes.GetId<ChangeId>(0));
			}

			file.NumRevisions = num_revs;
			plan.Result.NumRevisions += num_revs;
		}

		CR_TRY_ASSIGN(Statement change_files, db.Prepare("SELECT File FROM Revisions WHERE Change = ?1"));

		for (const ChangeId change_id : affected_changes)
		{
			change_files.Reset();
			CR_TRY(change_files.BindId(1, change_id));
			bool any_remaining = false;

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, change_files.Step());

				if (!has_row)
				{
					break;
				}

				if (!plan.MatchedFiles.Contains(change_files.GetId<FileId>(0)))
				{
					any_remaining = true;
					break;
				}
			}

			if (!any_remaining)
			{
				plan.EmptyChanges.PushBack(change_id);
			}
		}

		plan.Result.NumChangesRemoved = plan.EmptyChanges.Size();

		CR_TRY_ASSIGN(Statement count_lock, db.Prepare("SELECT 1 FROM Locks WHERE File = ?1"));

		for (const ObliteratedFile& file : plan.Result.Files)
		{
			count_lock.Reset();
			CR_TRY(count_lock.BindId(1, file.File));
			CR_TRY_ASSIGN(const bool locked, count_lock.Step());

			if (locked)
			{
				++plan.Result.NumLocksRemoved;
			}
		}

		CR_TRY_ASSIGN(
			Statement by_target,
			db.Prepare("SELECT TargetFile, TargetChange FROM Integrations WHERE TargetFile = ?1"));
		CR_TRY_ASSIGN(
			Statement by_source,
			db.Prepare("SELECT TargetFile, TargetChange FROM Integrations WHERE SourceFile = ?1"));
		HashMap<FileId, HashSet<ChangeId>> counted_integrations;

		auto count_integration = [&](FileId target, ChangeId target_change) {
			if (counted_integrations[target].Insert(target_change))
			{
				++plan.Result.NumIntegrationsRemoved;
			}
		};

		for (const ObliteratedFile& file : plan.Result.Files)
		{
			by_target.Reset();
			CR_TRY(by_target.BindId(1, file.File));

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, by_target.Step());

				if (!has_row)
				{
					break;
				}

				count_integration(by_target.GetId<FileId>(0), by_target.GetId<ChangeId>(1));
			}

			by_source.Reset();
			CR_TRY(by_source.BindId(1, file.File));

			while (true)
			{
				CR_TRY_ASSIGN(const bool has_row, by_source.Step());

				if (!has_row)
				{
					break;
				}

				count_integration(by_source.GetId<FileId>(0), by_source.GetId<ChangeId>(1));
			}
		}
	}

	{
		CR_TRY_ASSIGN(
			Statement opened,
			db.Prepare("SELECT o.Workspace, o.FoldedPath, o.MoveSource, o.MoveTarget, o.LockFile, w.Stream "
			           "FROM Opened o JOIN Workspaces w ON w.Id = o.Workspace"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, opened.Step());

			if (!has_row)
			{
				break;
			}

			const WorkspaceId ws = opened.GetId<WorkspaceId>(0);
			const StringView folded_path = opened.GetText(1);
			const StreamId stream_id = opened.GetId<StreamId>(5);

			bool matches = MatchesStreamPath(pattern, stream_roots, stream_id, folded_path);

			if (!matches && !opened.IsColumnNull(4))
			{
				matches = plan.MatchedFiles.Contains(opened.GetId<FileId>(4));
			}

			if (!matches && !opened.IsColumnNull(2))
			{
				matches = MatchesStreamPath(pattern, stream_roots, stream_id, FoldPathCase(opened.GetText(2)).View());
			}

			if (!matches && !opened.IsColumnNull(3))
			{
				matches = MatchesStreamPath(pattern, stream_roots, stream_id, FoldPathCase(opened.GetText(3)).View());
			}

			if (matches)
			{
				plan.MatchedOpened.PushBack(OpenedKey{ws, String(folded_path)});
			}
		}

		plan.Result.NumOpenedRemoved = plan.MatchedOpened.Size();
	}

	{
		CR_TRY_ASSIGN(
			Statement shelved,
			db.Prepare("SELECT sf.PendingChange, sf.FoldedPath, sf.MoveSource, w.Stream "
			           "FROM ShelvedFiles sf "
			           "JOIN PendingChanges pc ON pc.Id = sf.PendingChange "
			           "JOIN Workspaces w ON w.Id = pc.Workspace"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, shelved.Step());

			if (!has_row)
			{
				break;
			}

			const PendingChangeId change = shelved.GetId<PendingChangeId>(0);
			const StringView folded_path = shelved.GetText(1);
			const StreamId stream_id = shelved.GetId<StreamId>(3);

			bool matches = MatchesStreamPath(pattern, stream_roots, stream_id, folded_path);

			if (!matches && !shelved.IsColumnNull(2))
			{
				matches = MatchesStreamPath(pattern, stream_roots, stream_id, FoldPathCase(shelved.GetText(2)).View());
			}

			if (matches)
			{
				plan.MatchedShelved.PushBack(ShelvedKey{change, String(folded_path)});
			}
		}

		plan.Result.NumShelvedRemoved = plan.MatchedShelved.Size();
	}

	{
		HashSet<String> plans_seen;
		CR_TRY_ASSIGN(
			Statement plans,
			db.Prepare("SELECT sp.Key, spf.Path, spf.MoveSource, w.Stream "
			           "FROM SubmitPlanFiles spf "
			           "JOIN SubmitPlans sp ON sp.Key = spf.Plan "
			           "JOIN Workspaces w ON w.Id = sp.Workspace"));

		while (true)
		{
			CR_TRY_ASSIGN(const bool has_row, plans.Step());

			if (!has_row)
			{
				break;
			}

			const StringView key = plans.GetText(0);
			const StringView path = plans.GetText(1);
			const StringView move_source = plans.GetText(2);
			const StreamId stream_id = plans.GetId<StreamId>(3);

			bool matches = MatchesStreamPath(pattern, stream_roots, stream_id, FoldPathCase(path).View());

			if (!matches && !move_source.IsEmpty())
			{
				matches = MatchesStreamPath(pattern, stream_roots, stream_id, FoldPathCase(move_source).View());
			}

			if (matches && plans_seen.Insert(String(key)))
			{
				plan.MatchedPlans.EmplaceBack(key);
			}
		}

		plan.Result.NumPlansRemoved = plan.MatchedPlans.Size();
	}

	return plan;
}

} // namespace

Result<ObliterateResult> ObliterateServerPath(Depot& depot, const ObliterateOptions& options)
{
	CR_TRY_ASSIGN(const PathPattern pattern, ResolveObliteratePattern(depot, options));

	if (options.bPreview)
	{
		DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
		CR_TRY_ASSIGN(Transaction snapshot, Transaction::BeginRead(reader.Get()));
		CR_TRY_ASSIGN(ObliteratePlan plan, ComputePlan(reader.Get(), pattern, true));

		return std::move(plan.Result);
	}

	DatabasePool::WriterAccess writer = depot.GetPool().AcquireWriter();
	Database& db = writer.Get();
	CR_TRY_ASSIGN(Transaction transaction, Transaction::Begin(db));
	CR_TRY_ASSIGN(ObliteratePlan plan, ComputePlan(db, pattern, false));

	if (!plan.MatchedOpened.IsEmpty())
	{
		CR_TRY_ASSIGN(Statement del_opened, db.Prepare("DELETE FROM Opened WHERE Workspace = ?1 AND FoldedPath = ?2"));

		for (const OpenedKey& key : plan.MatchedOpened)
		{
			del_opened.Reset();
			CR_TRY(del_opened.BindAll(key.Workspace, key.FoldedPath.View()));
			CR_TRY(del_opened.Run());
		}
	}

	if (!plan.MatchedShelved.IsEmpty())
	{
		CR_TRY_ASSIGN(
			Statement del_shelved,
			db.Prepare("DELETE FROM ShelvedFiles WHERE PendingChange = ?1 AND FoldedPath = ?2"));

		for (const ShelvedKey& key : plan.MatchedShelved)
		{
			del_shelved.Reset();
			CR_TRY(del_shelved.BindAll(key.Change, key.FoldedPath.View()));
			CR_TRY(del_shelved.Run());
		}

		CR_TRY(db.Execute(
			"DELETE FROM Shelves WHERE NOT EXISTS "
			"(SELECT 1 FROM ShelvedFiles sf WHERE sf.PendingChange = Shelves.PendingChange)"));
	}

	if (!plan.MatchedPlans.IsEmpty())
	{
		CR_TRY_ASSIGN(Statement del_plan, db.Prepare("DELETE FROM SubmitPlans WHERE Key = ?1"));

		for (const String& key : plan.MatchedPlans)
		{
			del_plan.Reset();
			CR_TRY(del_plan.BindText(1, key.View()));
			CR_TRY(del_plan.Run());
		}
	}

	if (!plan.MatchedFiles.IsEmpty())
	{
		CR_TRY_ASSIGN(Statement del_lock, db.Prepare("DELETE FROM Locks WHERE File = ?1"));
		CR_TRY_ASSIGN(Statement del_target_integrations, db.Prepare("DELETE FROM Integrations WHERE TargetFile = ?1"));
		CR_TRY_ASSIGN(Statement del_source_integrations, db.Prepare("DELETE FROM Integrations WHERE SourceFile = ?1"));
		CR_TRY_ASSIGN(
			Statement clear_source,
			db.Prepare("UPDATE Revisions SET SourceFile = NULL WHERE SourceFile = ?1"));
		CR_TRY_ASSIGN(Statement del_revs, db.Prepare("DELETE FROM Revisions WHERE File = ?1"));
		CR_TRY_ASSIGN(Statement del_file, db.Prepare("DELETE FROM Files WHERE Id = ?1"));

		for (const ObliteratedFile& file : plan.Result.Files)
		{
			del_lock.Reset();
			CR_TRY(del_lock.BindId(1, file.File));
			CR_TRY(del_lock.Run());

			del_target_integrations.Reset();
			CR_TRY(del_target_integrations.BindId(1, file.File));
			CR_TRY(del_target_integrations.Run());

			del_source_integrations.Reset();
			CR_TRY(del_source_integrations.BindId(1, file.File));
			CR_TRY(del_source_integrations.Run());

			clear_source.Reset();
			CR_TRY(clear_source.BindId(1, file.File));
			CR_TRY(clear_source.Run());

			del_revs.Reset();
			CR_TRY(del_revs.BindId(1, file.File));
			CR_TRY(del_revs.Run());

			del_file.Reset();
			CR_TRY(del_file.BindId(1, file.File));
			CR_TRY(del_file.Run());
		}
	}

	if (!plan.EmptyChanges.IsEmpty())
	{
		CR_TRY_ASSIGN(
			Statement del_change,
			db.Prepare("DELETE FROM Changes WHERE Id = ?1 "
			           "AND NOT EXISTS (SELECT 1 FROM Revisions WHERE Change = ?1)"));

		for (const ChangeId change_id : plan.EmptyChanges)
		{
			del_change.Reset();
			CR_TRY(del_change.BindId(1, change_id));
			CR_TRY(del_change.Run());
		}
	}

	CR_TRY(transaction.Commit());

	return std::move(plan.Result);
}

Result<ObliterateResult> ObliterateServerPath(StringView root, const ObliterateOptions& options)
{
	Depot depot;
	CR_TRY(depot.Open(root, 1));
	Result<ObliterateResult> result = ObliterateServerPath(depot, options);
	depot.Close();

	return result;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/DiffFiles.hpp>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/ChunkCache.hpp>
#include <Crumb/Client/Workspace/HaveList.hpp>
#include <Crumb/Client/Workspace/StoredFormReader.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/RevisionSpec.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>
#include <Crumb/Common/Text/UnifiedDiff.hpp>

#include <algorithm>

namespace CR {

namespace {

constexpr size_t kNoLookup = ~size_t(0);

constexpr StringView kAbsentLabel = "/dev/null";

struct DiffSide
{
	String LocalPath;
	Optional<FileRecord> Revision;
	Optional<PendingChangeId> ShelfChange;
	size_t Lookup = kNoLookup;
	size_t ShelfLookup = kNoLookup;
	bool bAbsent = false;
};

struct ShelfQuery
{
	PendingChangeId Change = kDefaultPendingChange;
	String StreamPath;
};

struct DiffItem
{
	String StreamPath;
	String StreamRoot;
	FileType LocalType;
	DiffSide Base;
	DiffSide Other;
};

FileRecord ToFileRecord(const HaveRow& have)
{
	FileRecord record;
	record.StreamPath = have.Path;
	record.Change = have.Change;
	record.Action = EFileAction::Edit;
	record.Type = have.Type;
	record.ContentId = have.ContentId;
	record.Size = have.StoredSize;

	return record;
}

Result<RevisionSelector> ParseAgainst(StringView text)
{
	const String spec = text.StartsWith("#") ? Format("x{}", text) : String(text);
	CR_TRY_ASSIGN(const RevisionSpec parsed, RevisionSpec::Parse(spec.View()));

	if (!parsed.HasRevision() || (!text.StartsWith("#") && !parsed.Path.IsEmpty()))
	{
		return CR_MAKE_ERROR("-Against takes a revision such as @1204, #3, #head or #have, not '{}'", text);
	}

	return parsed.Revision;
}

class DiffPlanner
{
public:
	DiffPlanner(Workspace& workspace) : mWorkspace(workspace) {}

	ClientResult<> SetRevision(DiffSide& side, StringView stream_path, const RevisionSelector& selector)
	{
		if (selector.Is<RevisionHave>())
		{
			CR_TRY_ASSIGN(const Optional<HaveRow> have, mWorkspace.GetHaveList().Find(stream_path));

			if (have.HasValue())
			{
				side.Revision = ToFileRecord(*have);
			}
			else
			{
				side.bAbsent = true;
			}

			return {};
		}

		if (const RevisionShelf* shelf = selector.TryGet<RevisionShelf>())
		{
			side.ShelfLookup = mShelfQueries.Size();
			mShelfQueries.PushBack(ShelfQuery{shelf->Change, String(stream_path)});

			return {};
		}

		RevisionQuery query;
		query.StreamPath = stream_path;

		if (const RevisionAtChange* at_change = selector.TryGet<RevisionAtChange>())
		{
			query.AtChange = at_change->Change;
		}
		else if (const RevisionNumber* number = selector.TryGet<RevisionNumber>())
		{
			query.Number = number->Number;
		}
		else if (!selector.Is<RevisionHead>())
		{
			return RemoteError(CR_MAKE_ERROR("Unsupported revision selector for diff"));
		}

		side.Lookup = mQueries.Size();
		mQueries.PushBack(std::move(query));

		return {};
	}

	ClientResult<> SetRevisionAt(DiffSide& side, StringView stream_path, ChangeId change)
	{
		CR_TRY_ASSIGN(const Optional<HaveRow> have, mWorkspace.GetHaveList().Find(stream_path));

		if (have.HasValue() && have->Change == change)
		{
			side.Revision = ToFileRecord(*have);

			return {};
		}

		RevisionAtChange at_change;
		at_change.Change = change;

		return SetRevision(side, stream_path, RevisionSelector(at_change));
	}

	ClientResult<> SetLocal(DiffSide& side, StringView stream_path)
	{
		CR_TRY_ASSIGN(side.LocalPath, mWorkspace.ToLocalPath(stream_path));

		if (!FileExists(side.LocalPath.View()))
		{
			side.LocalPath = String();
			side.bAbsent = true;
		}

		return {};
	}

	ClientResult<> PlanDefault(DiffItem& item, const RevisionSelector& against)
	{
		HaveList& have_list = mWorkspace.GetHaveList();
		CR_TRY_ASSIGN(const Optional<OpenedRow> opened, have_list.FindOpened(item.StreamPath.View()));
		CR_TRY_ASSIGN(const Optional<HaveRow> have, have_list.Find(item.StreamPath.View()));
		item.LocalType = opened.HasValue() ? opened->Type : (have.HasValue() ? have->Type : FileType());
		const bool local_absent = opened.HasValue() && IsRemovingAction(opened->Action);

		if (opened.HasValue() && opened->Action == EFileAction::MoveDelete && !opened->MoveTarget.IsEmpty())
		{
			CR_TRY(SetLocal(item.Other, opened->MoveTarget.View()));
		}
		else if (local_absent)
		{
			item.Other.bAbsent = true;
		}
		else
		{
			CR_TRY(SetLocal(item.Other, item.StreamPath.View()));
		}

		if (against.HasValue())
		{
			return SetRevision(item.Base, item.StreamPath.View(), against);
		}

		if (!opened.HasValue())
		{
			if (!have.HasValue())
			{
				return RemoteError(EErrorCode::NotFound, Format("{} is neither opened nor in the have list", item.StreamPath));
			}

			item.Base.Revision = ToFileRecord(*have);

			return {};
		}

		if (IsOpenedOnOwnBase(*opened))
		{
			return SetRevisionAt(item.Base, item.StreamPath.View(), opened->BaseChange);
		}

		if (opened->Action == EFileAction::MoveAdd && !opened->MoveSource.IsEmpty())
		{
			CR_TRY_ASSIGN(const Optional<OpenedRow> source, have_list.FindOpened(opened->MoveSource.View()));

			if (source.HasValue())
			{
				return SetRevisionAt(item.Base, opened->MoveSource.View(), source->BaseChange);
			}
		}

		item.Base.bAbsent = true;

		return {};
	}

	ClientResult<> RunLookups(Connection& connection, StringView stream)
	{
		for (size_t start = 0; start < mQueries.Size(); start += kMaxRevisionQueriesPerRequest)
		{
			ResolveRevisionsRequest request;
			request.Stream = stream;

			for (size_t index = start; index < std::min(mQueries.Size(), start + kMaxRevisionQueriesPerRequest); ++index)
			{
				request.Queries.PushBack(mQueries[index]);
			}

			CR_TRY_ASSIGN(ResolveRevisionsResponse response, connection.Request<ResolveRevisionsResponse>(request));

			if (response.Files.Size() != request.Queries.Size())
			{
				return RemoteError(CR_MAKE_ERROR("ResolveRevisions answered {} of {} queries", response.Files.Size(), request.Queries.Size()));
			}

			for (FileRecord& record : response.Files)
			{
				mFound.PushBack(std::move(record));
			}
		}

		if (!mShelfQueries.IsEmpty())
		{
			HashMap<PendingChangeId, Array<String>> patterns_by_shelf;
			HashMap<PendingChangeId, HashSet<String>> seen_by_shelf;

			for (const ShelfQuery& query : mShelfQueries)
			{
				const String folded = FoldPathCase(query.StreamPath.View());

				if (seen_by_shelf[query.Change].Insert(folded))
				{
					patterns_by_shelf[query.Change].PushBack(query.StreamPath);
				}
			}

			HashMap<PendingChangeId, HashMap<String, FileRecord>> shelf_files;

			for (const auto& entry : patterns_by_shelf)
			{
				const Span<const String> patterns =
					entry.Value.Size() <= kMaxPatternsPerRequest
				        ? Span<const String>(entry.Value.Data(), entry.Value.Size())
				        : Span<const String>();
				CR_TRY_ASSIGN(ShelfDescription described, DescribeShelf(connection, entry.Key, patterns));

				if (FoldPathCase(described.Shelf.Stream.View()) != FoldPathCase(stream))
				{
					return RemoteError(
						EErrorCode::NotFound,
						Format("Shelf {} is in stream {}, not {}", entry.Key, described.Shelf.Stream, stream));
				}

				HashMap<String, FileRecord> indexed;
				indexed.Reserve(described.Files.Size());

				for (const ShelvedFileRecord& sf : described.Files)
				{
					if (!IsRemovingAction(sf.Action))
					{
						FileRecord rec;
						rec.StreamPath = sf.StreamPath;
						rec.Action = sf.Action;
						rec.Type = sf.Type;
						rec.ContentId = sf.ContentId;
						rec.Size = sf.Size;
						indexed.Insert(FoldPathCase(sf.StreamPath.View()), std::move(rec));
					}
				}

				shelf_files.Insert(entry.Key, std::move(indexed));
			}

			mShelfFound.Reserve(mShelfQueries.Size());

			for (const ShelfQuery& query : mShelfQueries)
			{
				const HashMap<String, FileRecord>& indexed = shelf_files.Find(query.Change)->Value;
				const auto found = indexed.Find(FoldPathCase(query.StreamPath.View()));

				if (found != indexed.end())
				{
					mShelfFound.PushBack(Optional<FileRecord>(found->Value));
				}
				else
				{
					mShelfFound.PushBack(Optional<FileRecord>());
				}
			}
		}

		return {};
	}

	void Settle(DiffSide& side) const
	{
		if (side.ShelfLookup != kNoLookup)
		{
			const Optional<FileRecord>& found = mShelfFound[side.ShelfLookup];

			if (!found.HasValue())
			{
				side.bAbsent = true;
			}
			else
			{
				side.Revision = *found;
				side.ShelfChange = mShelfQueries[side.ShelfLookup].Change;
			}

			return;
		}

		if (side.Lookup == kNoLookup)
		{
			return;
		}

		const FileRecord& found = mFound[side.Lookup];

		if (IsRemovingAction(found.Action) || found.Change == ChangeId(0))
		{
			side.bAbsent = true;
		}
		else
		{
			side.Revision = found;
		}
	}

private:
	Workspace& mWorkspace;
	Array<RevisionQuery> mQueries;
	Array<FileRecord> mFound;
	Array<ShelfQuery> mShelfQueries;
	Array<Optional<FileRecord>> mShelfFound;
};

String LabelSide(const DiffItem& item, const DiffSide& side)
{
	if (side.bAbsent)
	{
		return String(kAbsentLabel);
	}

	if (!side.LocalPath.IsEmpty())
	{
		return side.LocalPath;
	}

	if (side.ShelfChange.HasValue())
	{
		return Format("{}/{}@{}", item.StreamRoot, side.Revision->StreamPath, *side.ShelfChange);
	}

	return Format("{}/{}@{}", item.StreamRoot, side.Revision->StreamPath, side.Revision->Change);
}

FileType SideType(const DiffItem& item, const DiffSide& side)
{
	return side.Revision.HasValue() ? side.Revision->Type : item.LocalType;
}

ClientResult<String> ReadSideText(Connection& connection, ChunkCache* cache, const DiffItem& item, const DiffSide& side)
{
	if (side.bAbsent)
	{
		return String();
	}

	if (!side.LocalPath.IsEmpty())
	{
		Result<ByteBuffer> bytes = ReadFileBytes(side.LocalPath.View());

		if (!bytes)
		{
			return RemoteError(std::move(bytes.error()));
		}

		String text(StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()));
		NormalizeLineEndingsInPlace(text);

		return text;
	}

	(void)item;
	String text;
	text.Reserve(static_cast<size_t>(side.Revision->Size));
	CR_TRY(ReadContent(connection, cache, side.Revision->ContentId, side.Revision->Size, [&](ConstByteView bytes) -> Result<> {
		text.Append(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

		return {};
	}));

	return text;
}

ClientResult<> MeasureSide(const DiffItem& item, const DiffSide& side, uint64& out_size, ContentHash& out_id)
{
	if (side.bAbsent)
	{
		out_size = 0;
		out_id = ContentHash();

		return {};
	}

	if (!side.LocalPath.IsEmpty())
	{
		Result<StoredFormHash> hashed = HashStoredForm(side.LocalPath.View(), item.LocalType);

		if (!hashed)
		{
			return RemoteError(std::move(hashed.error()));
		}

		out_size = hashed->Size;
		out_id = hashed->Id;

		return {};
	}

	out_size = side.Revision->Size;
	out_id = side.Revision->ContentId;

	return {};
}

ClientResult<String> LoadLocalTextSide(const DiffSide& side, uint64& out_size, ContentHash& out_id)
{
	Result<ByteBuffer> bytes = ReadFileBytes(side.LocalPath.View());

	if (!bytes)
	{
		return RemoteError(std::move(bytes.error()));
	}

	String text(StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()));
	NormalizeLineEndingsInPlace(text);
	out_size = text.Size();
	out_id = HashContent(ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()));

	return text;
}

ClientResult<DiffedFile> DiffOne(
	const Workspace& workspace,
	Connection& connection,
	ChunkCache*& cache,
	ChunkCache& own_cache,
	const DiffItem& item,
	size_t context_lines,
	DiffSink sink)
{
	DiffedFile file;
	file.StreamPath = item.StreamPath;
	file.BaseLabel = LabelSide(item, item.Base);
	file.OtherLabel = LabelSide(item, item.Other);
	file.bBinary = (!item.Base.bAbsent && SideType(item, item.Base).Base == EFileTypeBase::Binary) ||
	               (!item.Other.bAbsent && SideType(item, item.Other).Base == EFileTypeBase::Binary);

	if (file.bBinary)
	{
		CR_TRY(MeasureSide(item, item.Base, file.BaseSize, file.BaseId));
		CR_TRY(MeasureSide(item, item.Other, file.OtherSize, file.OtherId));
		file.bDiffers = item.Base.bAbsent != item.Other.bAbsent || file.BaseId != file.OtherId;
		CR_TRY(sink(Format(
						"Binary files {} ({} bytes, {}) and {} ({} bytes, {}) {}\n",
						file.BaseLabel,
						file.BaseSize,
						file.BaseId,
						file.OtherLabel,
						file.OtherSize,
						file.OtherId,
						file.bDiffers ? "differ" : "are the same")
		                .View()));

		return file;
	}

	Optional<String> loaded_base;
	Optional<String> loaded_other;

	if (!item.Base.bAbsent && !item.Base.LocalPath.IsEmpty())
	{
		CR_TRY_ASSIGN(loaded_base, LoadLocalTextSide(item.Base, file.BaseSize, file.BaseId));
	}
	else
	{
		CR_TRY(MeasureSide(item, item.Base, file.BaseSize, file.BaseId));
	}

	if (!item.Other.bAbsent && !item.Other.LocalPath.IsEmpty())
	{
		CR_TRY_ASSIGN(loaded_other, LoadLocalTextSide(item.Other, file.OtherSize, file.OtherId));
	}
	else
	{
		CR_TRY(MeasureSide(item, item.Other, file.OtherSize, file.OtherId));
	}

	file.bDiffers = item.Base.bAbsent != item.Other.bAbsent || file.BaseId != file.OtherId;

	if (!file.bDiffers)
	{
		return file;
	}

	auto read_side = [&](const DiffSide& side, Optional<String>& preloaded) -> ClientResult<String> {
		if (preloaded.HasValue())
		{
			return std::move(*preloaded);
		}

		if (!side.bAbsent && side.LocalPath.IsEmpty() && cache == nullptr)
		{
			CR_TRY(own_cache.Open(workspace.GetCacheFolder().View(), workspace.GetConfig().CacheMaxSize));
			cache = &own_cache;
		}

		return ReadSideText(connection, cache, item, side);
	};

	CR_TRY_ASSIGN(const String base_text, read_side(item.Base, loaded_base));
	CR_TRY_ASSIGN(const String other_text, read_side(item.Other, loaded_other));
	const Array<DiffEdit> edits = DiffText(base_text.View(), other_text.View());
	UnifiedDiffSettings settings;
	settings.BaseLabel = file.BaseLabel.View();
	settings.OtherLabel = file.OtherLabel.View();
	settings.ContextLines = context_lines;
	const String text = FormatUnifiedDiff(base_text.View(), other_text.View(), Span<const DiffEdit>(edits.Data(), edits.Size()), settings);

	if (!text.IsEmpty())
	{
		CR_TRY(sink(text.View()));
	}

	return file;
}

bool NamesManyFiles(const Workspace& workspace, StringView stream_path, StringView typed)
{
	if (stream_path.IsEmpty() || typed.EndsWith("/") || typed.Contains("...") || typed.Contains("*"))
	{
		return true;
	}

	return FolderExists(JoinPath(workspace.GetRoot(), stream_path).View());
}

} // namespace

ClientResult<DiffFilesResult> DiffFiles(Workspace& workspace, Connection& connection, const DiffOptions& options, DiffSink sink)
{
	RevisionSelector against;

	if (!options.Against.IsEmpty())
	{
		CR_TRY_ASSIGN(against, ParseAgainst(options.Against));
	}

	const String stream = workspace.GetConfig().Stream;
	DiffPlanner planner(workspace);
	Array<DiffItem> items;

	auto add_default = [&](StringView stream_path) -> ClientResult<> {
		DiffItem& item = items.EmplaceBack();
		item.StreamPath = stream_path;
		item.StreamRoot = stream;

		return planner.PlanDefault(item, against);
	};

	auto add_changed = [&](Span<const String> paths) -> ClientResult<> {
		StatusOptions status;
		status.Paths = paths;
		status.CurrentFolder = options.CurrentFolder;
		status.bFindMoves = false;
		status.pTasks = options.pTasks;
		CR_TRY_ASSIGN(const WorkspaceScan scan, GetStatus(workspace, nullptr, status));

		for (const WorkspaceFileStatus& found : scan.Files)
		{
			if (found.State == EWorkspaceFileState::Hijacked)
			{
				CR_TRY(add_default(found.StreamPath.View()));
			}
			else if (found.State == EWorkspaceFileState::Opened && found.Opened.HasValue())
			{
				const OpenedRow& opened = *found.Opened;

				if (opened.Action == EFileAction::MoveDelete && !opened.MoveTarget.IsEmpty())
				{
					continue;
				}

				CR_TRY(add_default(found.StreamPath.View()));
			}
		}

		return {};
	};

	if (options.Paths.IsEmpty())
	{
		CR_TRY(add_changed(Span<const String>()));
	}

	for (const String& typed : options.Paths)
	{
		CR_TRY_ASSIGN(const RevisionSpec spec, RevisionSpec::Parse(typed.View()));

		if (spec.Path.IsEmpty())
		{
			return RemoteError(CR_MAKE_ERROR("'{}' names no file", typed));
		}

		String stream_path;

		if (spec.Path.View().StartsWith("//"))
		{
			CR_TRY_ASSIGN(const DepotPath depot_path, DepotPath::Parse(spec.Path.View()));

			if (FoldPathCase(depot_path.StreamRoot()) != FoldPathCase(stream.View()))
			{
				return RemoteError(CR_MAKE_ERROR("{} is not in this workspace's stream, {}", spec.Path, stream));
			}

			stream_path = depot_path.StreamPath();
		}
		else
		{
			CR_TRY_ASSIGN(stream_path, workspace.ResolveStreamPath(spec.Path.View(), options.CurrentFolder));
		}

		if (!spec.HasRevision() && NamesManyFiles(workspace, stream_path.View(), spec.Path.View()))
		{
			const String one[] = {spec.Path};
			CR_TRY(add_changed(Span<const String>(one, 1)));
			continue;
		}

		if (!spec.HasRevision())
		{
			CR_TRY(add_default(stream_path.View()));
			continue;
		}

		DiffItem& item = items.EmplaceBack();
		item.StreamPath = stream_path;
		item.StreamRoot = stream;
		CR_TRY(planner.SetRevision(item.Base, stream_path.View(), spec.Revision));

		if (against.HasValue())
		{
			CR_TRY(planner.SetRevision(item.Other, stream_path.View(), against));
		}
		else
		{
			CR_TRY_ASSIGN(const Optional<OpenedRow> opened, workspace.GetHaveList().FindOpened(stream_path.View()));
			CR_TRY_ASSIGN(const Optional<HaveRow> have, workspace.GetHaveList().Find(stream_path.View()));
			item.LocalType = opened.HasValue() ? opened->Type : (have.HasValue() ? have->Type : FileType());
			CR_TRY(planner.SetLocal(item.Other, stream_path.View()));
		}
	}

	CR_TRY(planner.RunLookups(connection, stream.View()));

	for (DiffItem& item : items)
	{
		planner.Settle(item.Base);
		planner.Settle(item.Other);

		if (item.Other.Revision.HasValue() && item.Other.LocalPath.IsEmpty() && item.Base.bAbsent && !item.Base.Revision.HasValue())
		{
			item.LocalType = item.Other.Revision->Type;
		}
	}

	ChunkCache own_cache;
	ChunkCache* cache = options.pCache;

	DiffFilesResult result;

	for (const DiffItem& item : items)
	{
		CR_TRY_ASSIGN(DiffedFile file, DiffOne(workspace, connection, cache, own_cache, item, options.ContextLines, sink));
		result.Files.PushBack(std::move(file));
	}

	return result;
}

} // namespace CR

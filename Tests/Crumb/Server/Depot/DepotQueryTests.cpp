// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>
#include <Crumb/Server/Depot/DepotSchema.hpp>

#include "DepotTestSupport.hpp"

using namespace CR;
using namespace CR::DepotDetail;

namespace {


String ListBetween(Depot& depot, StreamId stream, ChangeId from, ChangeId to, EDepotFileOrder order, Span<const PathPattern> patterns = {})
{
	DepotFileFilter filter;
	filter.Patterns = patterns;
	String text;
	DepotResult<> listed = depot.ForEachFileBetween(stream, from, to, filter, order, [&](const DepotRevision& revision) -> Result<> {
		text.Append(Format("{}{}@{}:{}", text.IsEmpty() ? "" : " ", revision.Path, revision.Change, revision.Action).View());

		return {};
	});

	return listed.has_value() ? text : String(listed.error().Message());
}


String ListAtHead(Depot& depot, StreamId stream, Span<const PathPattern> patterns)
{
	DepotFileFilter filter;
	filter.Patterns = patterns;
	String text;
	DepotResult<ChangeId> listed = depot.ForEachFileAt(stream, {}, filter, [&](const DepotRevision& revision) -> Result<> {
		text.Append(Format("{}{}@{}", text.IsEmpty() ? "" : " ", revision.Path, revision.Change).View());

		return {};
	});

	return listed.has_value() ? text : String(listed.error().Message());
}

Array<PathPattern> ParsePatterns(std::initializer_list<const char*> texts)
{
	Array<PathPattern> patterns;

	for (const char* text : texts)
	{
		patterns.PushBack(*PathPattern::Parse(text));
	}

	return patterns;
}


DepotResult<ChangeId> SubmitAction(DepotFixture& fixture, const char* path, EFileAction action, ChangeId have, uint32 version)
{
	Array<DepotOpenFile> files;
	DepotOpenFile& open = files.EmplaceBack();
	open.Path = path;
	open.HaveChange = have;
	CR_TRY_ASSIGN(const Array<DepotOpenedFile> opened, fixture.Store.OpenFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, action, files));
	const ChunkedContent content = MakeTestContent(path, version);
	const DepotSubmitFile file = MakeSubmitFile(path, action, opened[0].BaseChange, IsRemovingAction(action) ? nullptr : &content);

	return RunSubmit(fixture.Store, MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&file, 1), "Change"));
}

} // namespace

TEST_CASE("Depot: files between two changes list forwards and backwards, by change or by folded path")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String first[] = {"B/C.txt", "A.txt"};
	const String third[] = {"B/D.txt"};
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, first, "First") == ChangeId{1}));
	REQUIRE((SubmitAction(fixture, "A.txt", EFileAction::Edit, ChangeId{1}, 2) == ChangeId{2}));
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, third, "Third") == ChangeId{3}));
	REQUIRE((SubmitAction(fixture, "B/C.txt", EFileAction::Delete, ChangeId{3}, 0) == ChangeId{4}));

	CHECK(ListBetween(depot, fixture.Main, ChangeId{0}, ChangeId{4}, EDepotFileOrder::ByChange) == "A.txt@2:Edit B/D.txt@3:Add B/C.txt@4:Delete");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{0}, Depot::kNewestChange, EDepotFileOrder::ByFoldedPath) == "A.txt@2:Edit B/C.txt@4:Delete B/D.txt@3:Add");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{1}, ChangeId{2}, EDepotFileOrder::ByFoldedPath) == "A.txt@2:Edit");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{4}, ChangeId{1}, EDepotFileOrder::ByChange) == "A.txt@1:Add B/D.txt@1:Delete B/C.txt@1:Add");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{4}, ChangeId{1}, EDepotFileOrder::ByFoldedPath) == "A.txt@1:Add B/C.txt@1:Add B/D.txt@1:Delete");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{4}, ChangeId{3}, EDepotFileOrder::ByFoldedPath) == "B/C.txt@1:Add");

	const Array<PathPattern> under_b = ParsePatterns({"b/*.TXT", "B/..."});
	CHECK(ListBetween(depot, fixture.Main, ChangeId{4}, ChangeId{0}, EDepotFileOrder::ByFoldedPath, under_b) == "B/C.txt@0:Delete B/D.txt@0:Delete");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{0}, ChangeId{4}, EDepotFileOrder::ByChange, under_b) == "B/D.txt@3:Add B/C.txt@4:Delete");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{2}, ChangeId{2}, EDepotFileOrder::ByChange).IsEmpty());
	CHECK(ListBetween(depot, fixture.Main, ChangeId{0}, ChangeId{5}, EDepotFileOrder::ByChange).View().Find("no change") != kInvalidIndex);

	CHECK(ListAtHead(depot, fixture.Main, under_b) == "B/D.txt@3");
	const Array<PathPattern> scattered = ParsePatterns({"A.txt", "B/..."});
	CHECK(ListAtHead(depot, fixture.Main, scattered) == "A.txt@2 B/D.txt@3");

	// Exact-only pattern queries return live matches in ascending folded-path order, deduplicated and view-filtered.
	const Array<PathPattern> exact_unsorted = ParsePatterns({"b/d.txt", "B/C.txt", "Missing.txt", "a.TXT", "B/D.txt"});
	CHECK(ListAtHead(depot, fixture.Main, exact_unsorted) == "A.txt@2 B/D.txt@3");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{0}, ChangeId{4}, EDepotFileOrder::ByFoldedPath, exact_unsorted) ==
	      "A.txt@2:Edit B/C.txt@4:Delete B/D.txt@3:Add");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{4}, ChangeId{1}, EDepotFileOrder::ByFoldedPath, exact_unsorted) ==
	      "A.txt@1:Add B/C.txt@1:Add B/D.txt@1:Delete");
	CHECK(ListBetween(depot, fixture.Main, ChangeId{1}, ChangeId{2}, EDepotFileOrder::ByFoldedPath, exact_unsorted) ==
	      "A.txt@2:Edit");

	{
		const StringView view_lines[] = {"...", "-A.txt"};
		const Result<WorkspaceView> view = WorkspaceView::Parse(Span<const StringView>(view_lines, 2));
		REQUIRE(view.has_value());
		DepotFileFilter viewed_exact;
		viewed_exact.pView = &*view;
		viewed_exact.Patterns = exact_unsorted;
		String listed_text;
		REQUIRE(depot
		            .ForEachFileAt(
						fixture.Main,
						{},
						viewed_exact,
						[&](const DepotRevision& revision) -> Result<> {
							listed_text.Append(
								Format("{}{}@{}", listed_text.IsEmpty() ? "" : " ", revision.Path, revision.Change).View());

							return {};
						})
		            .has_value());
		CHECK(listed_text == "B/D.txt@3");
	}

	DepotFileFilter filter;
	CHECK(GetFilterFolderPrefix(filter).IsEmpty());
	const Array<PathPattern> maps = ParsePatterns({"Content/Maps/..."});
	filter.Patterns = maps;
	CHECK(GetFilterFolderPrefix(filter) == "content/maps/");
	const Array<PathPattern> starred = ParsePatterns({"a/b*/c.txt"});
	filter.Patterns = starred;
	CHECK(GetFilterFolderPrefix(filter) == "a/");
	const Array<PathPattern> anywhere = ParsePatterns({"*.cpp"});
	filter.Patterns = anywhere;
	CHECK(GetFilterFolderPrefix(filter).IsEmpty());
	const Array<PathPattern> siblings = ParsePatterns({"X/Yes/...", "x/YET/a.txt"});
	filter.Patterns = siblings;
	CHECK(GetFilterFolderPrefix(filter) == "x/");
	CHECK(GetFolderPrefixEnd("x/") == "x0");

	DepotResult<Array<DepotLogEntry>> all = depot.GetFileLog(fixture.Main, "A.txt", Depot::kAllRows);
	REQUIRE(all.has_value());
	CHECK(all->Size() == 2);
	CHECK(depot.GetFileLog(fixture.Main, "A.txt", 1)->Size() == 1);
	DepotResult<Array<DepotLogEntry>> early = depot.GetFileLog(fixture.Main, "A.txt", Depot::kAllRows, ChangeId{1});
	REQUIRE(early.has_value());
	REQUIRE(early->Size() == 1);
	CHECK((*early)[0].Revision.Change == ChangeId{1});
	CHECK(depot.GetFileLog(fixture.Main, "A.txt", Depot::kAllRows, ChangeId{0})->IsEmpty());

	DepotResult<Array<DepotChange>> changes = depot.GetChanges(fixture.Main, DepotFileFilter{}, Depot::kAllRows);
	REQUIRE(changes.has_value());
	CHECK(changes->Size() == 4);

	DepotResult<DepotChange> header = depot.DescribeChangeHeader(ChangeId{1});
	REQUIRE(header.has_value());
	CHECK(header->Description == "First");
	CHECK(header->NumFiles == 0);
	CHECK(depot.DescribeChangeHeader(ChangeId{1}, true)->NumFiles == 2);
	CHECK(depot.DescribeChangeHeader(ChangeId{9}).error().Code() == EErrorCode::NotFound);
}

TEST_CASE("Depot: a step 1 database with opened files and locks upgrades to step 2")
{
	TempPath root("DepotMigrate", true);
	const String meta = JoinPath(root.View(), Depot::kMetaFolder);
	REQUIRE(CreateFolders(meta.View()).has_value());
	const String database_path = JoinPath(meta.View(), Depot::kDatabaseName);

	{
		Result<Database> database = Database::Open(database_path.View(), EDatabaseOpenFlags::Create);
		REQUIRE(database.has_value());
		REQUIRE(MigrateDatabase(*database, GetDepotSchemaSteps().First(1)).has_value());
		REQUIRE(GetSchemaVersion(*database) == 1u);
		const String server = Format("INSERT INTO Server VALUES (1, '{}', 2, 0);", UUID().ToString());
		REQUIRE(database->Execute(server.View()).has_value());
		REQUIRE(database
		            ->Execute("INSERT INTO Users (Id, Name, FoldedName, PasswordHash, State, CreatedTime) "
		                      "VALUES (1, 'Admin', 'admin', '', 0, 0);"
		                      "INSERT INTO Permissions (Subject, IsGroup, Level, Pattern) VALUES ('admin', 0, 3, '//...');"
		                      "INSERT INTO Depots VALUES (1, 'Game', 'game', 0);"
		                      "INSERT INTO Streams VALUES (1, 1, 'Main', 'main', NULL, 0, 0, 0);"
		                      "INSERT INTO Workspaces VALUES (1, 'old-pc', 'old-pc', 1, 'pc', '/w', 1, '...', 0, 0);"
		                      "INSERT INTO Changes VALUES (1, 1, 1, 1, 'old-pc', 0, 'Old', NULL);"
		                      "INSERT INTO Files VALUES (1, 1, 'Old.bin', 'old.bin', 1, 0);"
		                      "INSERT INTO Revisions VALUES (1, 1, 1, 0, 1, 1, 0, NULL, 0, NULL);"
		                      "INSERT INTO Opened (Workspace, FoldedPath, Path, PendingChange, Action, BaseChange, TypeBase, "
		                      "TypeFlags, KeepHead, MoveSource) VALUES (1, 'old.bin', 'Old.bin', 0, 1, 1, 1, 1, 0, NULL);"
		                      "INSERT INTO Locks VALUES (1, 1);")
		            .has_value());
	}

	Depot depot;
	REQUIRE(depot.Open(root.View()).has_value());

	{
		DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
		CHECK(GetSchemaVersion(reader.Get()) == static_cast<uint32>(GetDepotSchemaSteps().Size()));
	}

	CHECK(GetDepotSchemaSteps().Size() == 3);
	Array<DepotOpenedFile> opened;
	REQUIRE(depot
	            .ForEachOpened(
					WorkspaceId{1},
					[&](const DepotOpenedFile& file) -> Result<> {
						opened.PushBack(file);

						return {};
					})
	            .has_value());
	REQUIRE(opened.Size() == 1);
	CHECK(opened[0].Path == "Old.bin");
	CHECK(opened[0].Action == EFileAction::Edit);
	CHECK(opened[0].bLocked);
	CHECK_FALSE(opened[0].bNeedsResolve);
	CHECK(opened[0].MoveTarget.IsEmpty());

	DepotResult<Optional<DepotLockHolder>> holder = depot.FindLock(StreamId{1}, "OLD.bin");
	REQUIRE(holder.has_value());
	REQUIRE(holder->HasValue());
	CHECK((*holder)->WorkspaceName == "old-pc");
	CHECK((*holder)->UserName == "Admin");
	CHECK((*holder)->Since == 0);
	CHECK(*depot.IsAdministrator(UserId{1}));

	DepotResult<DepotCreatedPendingChange> created = depot.CreatePendingChange(WorkspaceId{1}, UserId{1}, "New", UUID());
	REQUIRE(created.has_value());
	const DepotPendingChange* pending = &created->Change;
	CHECK(pending->Id == PendingChangeId{1});

	const PathPattern everything = *PathPattern::Parse("...");
	DepotResult<Array<DepotRevertedFile>> reverted = depot.RevertOpened(WorkspaceId{1}, UserId{1}, Span<const PathPattern>(&everything, 1));
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Size() == 1);
	CHECK((*reverted)[0].bLockReleased);
	CHECK(CountRows(depot, "Locks") == 0);

	Array<DepotOpenFile> files;
	DepotOpenFile& open = files.EmplaceBack();
	open.Path = "Old.bin";
	open.HaveChange = ChangeId{1};
	DepotResult<Array<DepotOpenedFile>> reopened = depot.OpenFiles(WorkspaceId{1}, UserId{1}, pending->Id, EFileAction::Edit, files);
	REQUIRE(reopened.has_value());
	CHECK((*reopened)[0].bLocked);
	CHECK(CountRows(depot, "Locks WHERE Time > 0") == 1);
}

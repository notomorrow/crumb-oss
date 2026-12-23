// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Server/Depot/DepotRows.hpp>

#include "DepotTestSupport.hpp"

using namespace CR;
using namespace CR::DepotDetail;

namespace {


Result<> OpenRaw(Depot& depot, WorkspaceId workspace, StringView path, EFileAction action, ChangeId base)
{
	DatabasePool::WriterAccess writer = depot.GetPool().AcquireWriter();
	CR_TRY_ASSIGN(
		Statement insert,
		writer->Prepare("INSERT INTO Opened (Workspace, FoldedPath, Path, PendingChange, Action, BaseChange, TypeBase, "
		                "TypeFlags, KeepHead) VALUES (?1, ?2, ?3, 0, ?4, ?5, 0, 0, 0)"));
	CR_TRY(insert.BindAll(workspace, FoldPathCase(path).View(), path, static_cast<int64>(action), base));

	return insert.Run();
}

String ChangeIds(const Array<DepotChange>& changes)
{
	String text;

	for (const DepotChange& change : changes)
	{
		text.Append(Format("{}{}", text.IsEmpty() ? "" : " ", change.Id).View());
	}

	return text;
}

String ListChanged(Depot& depot, StreamId stream, ChangeId from, ChangeId to)
{
	String text;
	DepotResult<> listed = depot.ForEachFileChanged(stream, from, to, DepotFileFilter{}, [&](const DepotRevision& revision) -> Result<> {
		text.Append(Format("{}{}@{}:{}", text.IsEmpty() ? "" : " ", revision.Path, revision.Change, revision.Action).View());

		return {};
	});

	return listed.has_value() ? text : String(listed.error().Message());
}

} // namespace

TEST_CASE("Depot: submits publish dense change numbers and the stream's state at each")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String first[] = {"B/C.txt", "A.txt"};
	const String second[] = {"D.txt"};
	const String third[] = {"B/E.txt"};
	DepotResult<ChangeId> change1 = AddAndSubmit(depot, fixture.Workspace, fixture.Admin, first, "First");
	REQUIRE(change1.has_value());
	DepotResult<ChangeId> change2 = AddAndSubmit(depot, fixture.Workspace, fixture.Admin, second, "Second");
	REQUIRE(change2.has_value());
	DepotResult<ChangeId> change3 = AddAndSubmit(depot, fixture.Workspace, fixture.Admin, third, "Third");
	REQUIRE(change3.has_value());
	CHECK(*change1 == ChangeId{1});
	CHECK(*change2 == ChangeId{2});
	CHECK(*change3 == ChangeId{3});
	CHECK(*depot.GetLatestChange() == ChangeId{3});
	CHECK(CountRows(depot, "Opened") == 0);

	CHECK(DescribeState(depot, fixture.Main, ChangeId{0}) == "");
	CHECK(DescribeState(depot, fixture.Main, ChangeId{1}) == "A.txt@1 B/C.txt@1");
	CHECK(DescribeState(depot, fixture.Main, ChangeId{2}) == "A.txt@1 B/C.txt@1 D.txt@2");
	CHECK(DescribeState(depot, fixture.Main, {}) == "A.txt@1 B/C.txt@1 B/E.txt@3 D.txt@2");
	DepotResult<ChangeId> beyond = depot.ForEachFileAt(fixture.Main, ChangeId{4}, DepotFileFilter{}, [](const DepotRevision&) -> Result<> {
		return {};
	});
	REQUIRE_FALSE(beyond.has_value());
	CHECK(beyond.error().Code() == EErrorCode::NotFound);

	const PathPattern pattern = *PathPattern::Parse("b/...");
	DepotFileFilter filter;
	filter.Patterns = Span<const PathPattern>(&pattern, 1);
	Array<String> filtered;
	REQUIRE(depot
	            .ForEachFileAt(
					fixture.Main,
					{},
					filter,
					[&](const DepotRevision& revision) -> Result<> {
						filtered.PushBack(revision.Path);

						return {};
					})
	            .has_value());
	REQUIRE(filtered.Size() == 2);
	CHECK(filtered[0] == "B/C.txt");

	WorkspaceView view = *WorkspaceView::Parse(Span<const StringView>({StringView("..."), StringView("-B/C.txt")}));
	DepotFileFilter view_filter;
	view_filter.pView = &view;
	size_t in_view = 0;
	REQUIRE(depot.ForEachFileAt(fixture.Main, {}, view_filter, [&](const DepotRevision&) -> Result<> {
					 ++in_view;

					 return {};
				 })
	            .has_value());
	CHECK(in_view == 3);

	DepotResult<Array<DepotChange>> all = depot.GetChanges(fixture.Main, DepotFileFilter{}, 10);
	REQUIRE(all.has_value());
	CHECK(ChangeIds(*all) == "3 2 1");
	CHECK(ChangeIds(*depot.GetChanges(fixture.Main, filter, 10)) == "3 1");
	CHECK(ChangeIds(*depot.GetChanges(fixture.Main, DepotFileFilter{}, 1)) == "3");
	CHECK(ChangeIds(*depot.GetChanges(fixture.Main, DepotFileFilter{}, 10, ChangeId{3})) == "2 1");

	Array<String> described;
	DepotResult<DepotChange> record = depot.DescribeChange(ChangeId{1}, [&](const DepotRevision& revision) -> Result<> {
		described.PushBack(revision.Path);

		return {};
	});
	REQUIRE(record.has_value());
	CHECK(record->Description == "First");
	CHECK(record->UserName == "admin");
	CHECK(record->WorkspaceName == "admin-pc");
	CHECK(record->Workspace == fixture.Workspace);
	CHECK(record->Stream == fixture.Main);
	CHECK(record->StreamRoot == "//Game/Main");
	CHECK(record->NumFiles == 2);
	CHECK(record->Time > 0);
	REQUIRE(described.Size() == 2);
	CHECK(described[0] == "B/C.txt");
	CHECK(depot.DescribeChange(ChangeId{9}).error().Code() == EErrorCode::NotFound);

	CHECK(ListChanged(depot, fixture.Main, ChangeId{1}, ChangeId{3}) == "D.txt@2:Add B/E.txt@3:Add");
	CHECK(ListChanged(depot, fixture.Main, ChangeId{0}, ChangeId{1}) == "B/C.txt@1:Add A.txt@1:Add");
	CHECK(ListChanged(depot, fixture.Main, ChangeId{3}, ChangeId{3}) == "");
	CHECK(ListChanged(depot, fixture.Main, ChangeId{2}, Depot::kNewestChange) == "B/E.txt@3:Add");
	CHECK(DescribeState(depot, fixture.Main, Depot::kNewestChange) == "A.txt@1 B/C.txt@1 B/E.txt@3 D.txt@2");

	const ChunkedContent a_content = MakeTestContent("A.txt", 1);
	DepotResult<DepotRevision> head = depot.ResolveRevision(fixture.Main, "a.TXT", RevisionSelector());
	REQUIRE(head.has_value());
	CHECK(head->Path == "A.txt");
	CHECK(head->Change == ChangeId{1});
	CHECK(head->Number == 1);
	CHECK(head->Content == a_content.Id);
	CHECK(head->Size == a_content.Size);
	CHECK(head->Type == FileType::Default(EFileTypeBase::Text));
	CHECK(depot.ResolveRevision(fixture.Main, "A.txt", RevisionNumber{1}).has_value());
	CHECK(depot.ResolveRevision(fixture.Main, "A.txt", RevisionAtChange{ChangeId{3}})->Change == ChangeId{1});
	CHECK(depot.ResolveRevision(fixture.Main, "A.txt", RevisionNumber{2}).error().Code() == EErrorCode::NotFound);
	CHECK(depot.ResolveRevision(fixture.Main, "A.txt", RevisionAtChange{ChangeId{0}}).error().Code() == EErrorCode::NotFound);
	CHECK(depot.ResolveRevision(fixture.Main, "A.txt", RevisionHave{}).error().Code() == EErrorCode::InvalidArgument);
	CHECK(depot.ResolveRevision(fixture.Main, "Z.txt", RevisionHead{}).error().Code() == EErrorCode::NotFound);

	DepotResult<Array<DepotLogEntry>> log = depot.GetFileLog(fixture.Main, "B/E.txt", 10);
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 1);
	CHECK((*log)[0].Revision.Change == ChangeId{3});
	CHECK((*log)[0].Revision.Number == 1);
	CHECK((*log)[0].Change.Description == "Third");
	CHECK((*log)[0].Change.UserName == "admin");
	CHECK((*log)[0].Change.WorkspaceName == "admin-pc");
	CHECK((*log)[0].Change.StreamRoot == "//Game/Main");

	Array<ChunkedContent> lists;
	REQUIRE(depot
	            .ForEachChunkList(
					Span<const ContentHash>(&a_content.Id, 1),
					[&](const ChunkedContent& content) -> Result<> {
						lists.PushBack(content);

						return {};
					})
	            .has_value());
	REQUIRE(lists.Size() == 1);
	CHECK(lists[0].Size == a_content.Size);
	REQUIRE(lists[0].Chunks.Size() == 1);
	CHECK(lists[0].Chunks[0] == a_content.Chunks[0]);
	CHECK(CountRows(depot, "ContentChunks") == 0);
	CHECK(CountRows(depot, "Chunks WHERE StagedTime IS NOT NULL") == 0);
}

TEST_CASE("Depot: a file edited, deleted and added again keeps one row and numbers its revisions")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String paths[] = {"Config.cdf", "Other.txt"};
	REQUIRE(AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add").has_value());

	const ChunkedContent edited = MakeTestContent("Config.cdf", 2);
	REQUIRE(OpenRaw(depot, fixture.Workspace, "Config.cdf", EFileAction::Edit, ChangeId{1}).has_value());
	DepotSubmitFile edit = MakeSubmitFile("Config.cdf", EFileAction::Edit, ChangeId{1}, &edited);
	DepotResult<ChangeId> change2 =
		RunSubmit(depot, MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&edit, 1), "Edit"));
	REQUIRE(change2.has_value());
	CHECK(*change2 == ChangeId{2});

	REQUIRE(OpenRaw(depot, fixture.Workspace, "Config.cdf", EFileAction::Delete, ChangeId{2}).has_value());
	DepotSubmitFile removal = MakeSubmitFile("Config.cdf", EFileAction::Delete, ChangeId{2}, nullptr);
	DepotResult<ChangeId> change3 =
		RunSubmit(depot, MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&removal, 1), "Delete"));
	REQUIRE(change3.has_value());
	CHECK(*change3 == ChangeId{3});
	CHECK(DescribeState(depot, fixture.Main, {}) == "Other.txt@1");
	CHECK(depot.ResolveRevision(fixture.Main, "Config.cdf", RevisionHead{}).error().Code() == EErrorCode::NotFound);

	const DepotAddFile again{"CONFIG.cdf", FileType::Default(EFileTypeBase::Text)};
	DepotResult<Array<DepotOpenedFile>> reopened = depot.OpenForAdd(fixture.Workspace, fixture.Admin, Span<const DepotAddFile>(&again, 1));
	REQUIRE(reopened.has_value());
	REQUIRE(reopened->Size() == 1);
	CHECK((*reopened)[0].BaseChange == ChangeId{3});

	const ChunkedContent readded = MakeTestContent("CONFIG.cdf", 4);
	DepotSubmitFile add = MakeSubmitFile("CONFIG.cdf", EFileAction::Add, ChangeId{3}, &readded);
	DepotResult<ChangeId> change4 =
		RunSubmit(depot, MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&add, 1), "Add again"));
	REQUIRE(change4.has_value());

	CHECK(CountRows(depot, "Files") == 2);
	CHECK(CountRows(depot, "Revisions") == 5);
	CHECK(DescribeState(depot, fixture.Main, ChangeId{1}) == "CONFIG.cdf@1 Other.txt@1");
	CHECK(DescribeState(depot, fixture.Main, ChangeId{2}) == "CONFIG.cdf@2 Other.txt@1");
	CHECK(DescribeState(depot, fixture.Main, ChangeId{3}) == "Other.txt@1");
	CHECK(DescribeState(depot, fixture.Main, ChangeId{4}) == "CONFIG.cdf@4 Other.txt@1");

	DepotResult<Array<DepotLogEntry>> log = depot.GetFileLog(fixture.Main, "config.cdf", 10);
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 4);
	CHECK((*log)[0].Revision.Number == 4);
	CHECK((*log)[0].Revision.Action == EFileAction::Add);
	CHECK((*log)[0].Revision.Content == readded.Id);
	CHECK((*log)[0].Change.Description == "Add again");
	CHECK((*log)[1].Revision.Number == 3);
	CHECK((*log)[1].Revision.Action == EFileAction::Delete);
	CHECK((*log)[1].Revision.Content.IsZero());
	CHECK((*log)[1].Revision.Size == 0);
	CHECK((*log)[2].Revision.Action == EFileAction::Edit);
	CHECK((*log)[2].Revision.Content == edited.Id);
	CHECK((*log)[3].Revision.Number == 1);

	CHECK(depot.ResolveRevision(fixture.Main, "Config.cdf", RevisionNumber{3}).error().Code() == EErrorCode::NotFound);
	CHECK(depot.ResolveRevision(fixture.Main, "Config.cdf", RevisionAtChange{ChangeId{2}})->Content == edited.Id);
	CHECK(depot.ResolveRevision(fixture.Main, "Config.cdf", RevisionNumber{4})->Path == "CONFIG.cdf");

	CHECK(ListChanged(depot, fixture.Main, ChangeId{1}, ChangeId{3}) == "CONFIG.cdf@3:Delete");
	CHECK(ListChanged(depot, fixture.Main, ChangeId{2}, ChangeId{4}) == "CONFIG.cdf@4:Add");
	CHECK(ChangeIds(*depot.GetChanges(fixture.Main, DepotFileFilter{}, 10)) == "4 3 2 1");
}

TEST_CASE("Depot: a commit that fails part way changes nothing")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String paths[] = {"One.txt", "Two.txt", "Three.txt"};
	Array<DepotAddFile> adds;

	for (const String& path : paths)
	{
		adds.PushBack(DepotAddFile{path, FileType::Default(EFileTypeBase::Text)});
	}

	REQUIRE(depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds).has_value());
	Array<DepotSubmitFile> files;
	MakeAddFiles(paths, 1, ChangeId{}, files);
	const DepotSubmitPlan plan = MakePlan(fixture.Workspace, fixture.Admin, files, "Three files");
	DepotResult<DepotBeginResult> begun = depot.BeginSubmit(plan);
	REQUIRE(begun.has_value());
	CHECK(begun->Stream == fixture.Main);
	CHECK(begun->Submitted == ChangeId{});
	CHECK(begun->MissingChunks.Size() == 3);
	REQUIRE(UploadForPlan(depot, plan, *begun).has_value());

	{
		DatabasePool::WriterAccess writer = depot.GetPool().AcquireWriter();
		REQUIRE(writer
		            ->Execute("PRAGMA foreign_keys = OFF;"
		                      "INSERT INTO Revisions (File, Change, Number, Action, TypeBase, TypeFlags, KeepHead, "
		                      "Content, Size) VALUES (3, 1, 1, 0, 0, 0, 0, NULL, 0);"
		                      "PRAGMA foreign_keys = ON;")
		            .has_value());
	}

	DepotResult<DepotCommitResult> failed =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Code() == EErrorCode::Internal);
	CHECK(*depot.GetLatestChange() == ChangeId{0});
	CHECK(CountRows(depot, "Changes") == 0);
	CHECK(CountRows(depot, "Files") == 0);
	CHECK(CountRows(depot, "Revisions") == 1);
	CHECK(CountRows(depot, "Opened") == 3);
	CHECK(CountRows(depot, "SubmitPlans") == 1);
	CHECK(CountRows(depot, "SubmitPlanFiles") == 3);
	CHECK(CountRows(depot, "Chunks WHERE StagedTime IS NOT NULL") == 3);
	CHECK(DescribeState(depot, fixture.Main, {}) == "");

	{
		DatabasePool::WriterAccess writer = depot.GetPool().AcquireWriter();
		REQUIRE(writer->Execute("DELETE FROM Revisions").has_value());
	}

	DepotResult<DepotCommitResult> committed =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE(committed.has_value());
	CHECK(committed->Change == ChangeId{1});
	CHECK_FALSE(committed->bAlreadyCommitted);
	CHECK(committed->Time > 0);
	CHECK(DescribeState(depot, fixture.Main, {}) == "One.txt@1 Three.txt@1 Two.txt@1");
	CHECK(CountRows(depot, "Chunks WHERE StagedTime IS NOT NULL") == 0);
	CHECK(CountRows(depot, "SubmitPlans") == 0);
	CHECK(CountRows(depot, "SubmitPlanFiles") == 0);
}

TEST_CASE("Depot: the submit key makes begin and commit safe to repeat, across a restart")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String paths[] = {"Main.cpp"};
	Array<DepotAddFile> adds;
	adds.PushBack(DepotAddFile{paths[0], FileType::Default(EFileTypeBase::Text)});
	REQUIRE(depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds).has_value());
	Array<DepotSubmitFile> files;
	MakeAddFiles(paths, 1, ChangeId{}, files);
	const DepotSubmitPlan plan = MakePlan(fixture.Workspace, fixture.Admin, files, "Once");

	DepotResult<DepotBeginResult> begun = depot.BeginSubmit(plan);
	REQUIRE(begun.has_value());
	DepotResult<DepotBeginResult> again = depot.BeginSubmit(plan);
	REQUIRE(again.has_value());
	CHECK(again->MissingChunks.Size() == 1);
	CHECK(CountRows(depot, "SubmitPlans") == 1);
	REQUIRE(UploadForPlan(depot, plan, *again).has_value());

	depot.Close();
	REQUIRE(depot.Open(fixture.Root.View()).has_value());

	DepotResult<DepotCommitResult> first =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE(first.has_value());
	CHECK_FALSE(first->bAlreadyCommitted);

	DepotResult<DepotCommitResult> retry =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE(retry.has_value());
	CHECK(retry->bAlreadyCommitted);
	CHECK(retry->Change == first->Change);
	CHECK(retry->Time == first->Time);
	CHECK(*depot.GetLatestChange() == first->Change);
	CHECK(CountRows(depot, "Changes") == 1);
	CHECK(CountRows(depot, "Revisions") == 1);

	DepotResult<DepotBeginResult> late_begin = depot.BeginSubmit(plan);
	REQUIRE(late_begin.has_value());
	CHECK(late_begin->Submitted == first->Change);
	CHECK(late_begin->MissingChunks.IsEmpty());

	DepotSubmitPlan fresh = plan;
	fresh.SubmitKey = UUID();
	DepotResult<DepotBeginResult> not_opened = depot.BeginSubmit(fresh);
	REQUIRE_FALSE(not_opened.has_value());
	CHECK(not_opened.error().Code() == EErrorCode::NotOpened);
	CHECK(depot.CommitSubmit(fixture.Workspace, fixture.Admin, fresh.SubmitKey, Depot::kDefaultPendingChange).error().Code() == EErrorCode::NotFound);

	DepotResult<DepotWorkspace> other = fixture.MakeWorkspace("other", fixture.Admin);
	REQUIRE(other.has_value());
	CHECK(depot.CommitSubmit(other->Id, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange).error().Code() == EErrorCode::InvalidArgument);

	DepotSubmitPlan no_description = fresh;
	no_description.Description = "  ";
	CHECK(depot.BeginSubmit(no_description).error().Code() == EErrorCode::InvalidArgument);
	DepotSubmitPlan no_key = fresh;
	no_key.SubmitKey = UUID::Invalid();
	CHECK(depot.BeginSubmit(no_key).error().Code() == EErrorCode::InvalidArgument);
}

TEST_CASE("Depot: stale plans are dropped by age and a new begin replaces the change's plan")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	const String paths[] = {"A.txt"};
	Array<DepotAddFile> adds;
	adds.PushBack(DepotAddFile{paths[0], FileType::Default(EFileTypeBase::Text)});
	REQUIRE(depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds).has_value());
	Array<DepotSubmitFile> files;
	MakeAddFiles(paths, 1, ChangeId{}, files);

	const DepotSubmitPlan first = MakePlan(fixture.Workspace, fixture.Admin, files, "First try");
	const DepotSubmitPlan second = MakePlan(fixture.Workspace, fixture.Admin, files, "Second try");
	REQUIRE(depot.BeginSubmit(first).has_value());
	REQUIRE(depot.BeginSubmit(second).has_value());
	CHECK(CountRows(depot, "SubmitPlans") == 1);
	CHECK(depot.CommitSubmit(fixture.Workspace, fixture.Admin, first.SubmitKey, Depot::kDefaultPendingChange).error().Code() == EErrorCode::NotFound);

	DepotResult<uint64> kept = depot.RemoveStalePlans(Depot::NowSeconds() - 60);
	REQUIRE(kept.has_value());
	CHECK(*kept == 0);
	DepotResult<uint64> dropped = depot.RemoveStalePlans(Depot::NowSeconds() + 1);
	REQUIRE(dropped.has_value());
	CHECK(*dropped == 1);
	CHECK(CountRows(depot, "SubmitPlanFiles") == 0);
	CHECK(depot.CommitSubmit(fixture.Workspace, fixture.Admin, second.SubmitKey, Depot::kDefaultPendingChange).error().Code() == EErrorCode::NotFound);
}

TEST_CASE("Depot: a second workspace's add of the same new path fails as already existing at commit and at begin")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	DepotResult<UserId> bob = depot.CreateUser("bob", "");
	REQUIRE(bob.has_value());
	DepotResult<DepotWorkspace> second = fixture.MakeWorkspace("bob-pc", *bob);
	REQUIRE(second.has_value());

	const String shared[] = {"Shared.txt"};
	const String both[] = {"Bob.txt", "Shared.txt"};
	Array<DepotAddFile> adds;
	adds.PushBack(DepotAddFile{"Shared.txt", FileType::Default(EFileTypeBase::Text)});
	REQUIRE(depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds).has_value());
	adds.PushBack(DepotAddFile{"Bob.txt", FileType::Default(EFileTypeBase::Text)});
	REQUIRE(depot.OpenForAdd(second->Id, *bob, adds).has_value());

	Array<DepotSubmitFile> bob_files;
	MakeAddFiles(both, 7, ChangeId{}, bob_files);
	const DepotSubmitPlan bob_plan = MakePlan(second->Id, *bob, bob_files, "Bob second");
	DepotResult<DepotBeginResult> bob_begun = depot.BeginSubmit(bob_plan);
	REQUIRE(bob_begun.has_value());
	REQUIRE(UploadForPlan(depot, bob_plan, *bob_begun).has_value());

	Array<DepotSubmitFile> files;
	MakeAddFiles(shared, 1, ChangeId{}, files);
	DepotResult<ChangeId> first = RunSubmit(depot, MakePlan(fixture.Workspace, fixture.Admin, files, "Admin first"));
	REQUIRE(first.has_value());

	DepotResult<DepotCommitResult> late =
		depot.CommitSubmit(second->Id, *bob, bob_plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE_FALSE(late.has_value());
	CHECK(late.error().Code() == EErrorCode::AlreadyExists);
	REQUIRE(late.error().Paths().Size() == 1);
	CHECK(late.error().Paths()[0] == "Shared.txt");
	CHECK(*depot.GetLatestChange() == *first);
	CHECK(DescribeState(depot, fixture.Main, {}) == "Shared.txt@1");
	CHECK(CountRows(depot, "Opened") == 2);
	CHECK(CountRows(depot, "SubmitPlans") == 1);

	DepotResult<DepotBeginResult> again = depot.BeginSubmit(bob_plan);
	REQUIRE_FALSE(again.has_value());
	CHECK(again.error().Code() == EErrorCode::AlreadyExists);
	REQUIRE(again.error().Paths().Size() == 1);
	CHECK(again.error().Paths()[0] == "Shared.txt");

	const PathPattern pattern = *PathPattern::Parse("Shared.txt");
	REQUIRE(depot.RevertFiles(second->Id, *bob, Span<const PathPattern>(&pattern, 1)).has_value());
	const DepotSubmitPlan rest = MakePlan(second->Id, *bob, Span<const DepotSubmitFile>(bob_files.Data(), 1), "Bob only");
	DepotResult<ChangeId> committed = RunSubmit(depot, rest);
	REQUIRE(committed.has_value());
	CHECK(*committed == ChangeId{2});
	CHECK(DescribeState(depot, fixture.Main, {}) == "Bob.txt@2 Shared.txt@1");
}

TEST_CASE("Depot: begin refuses what isn't opened and commit needs every chunk recorded and verified")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	ChunkedContent big;
	big.Size = 300;
	big.Chunks.PushBack(ContentChunk{MakeTestContent("a", 1).Id, 0, 100});
	big.Chunks.PushBack(ContentChunk{MakeTestContent("b", 1).Id, 100, 200});
	big.Id = MakeTestContent("big", 1).Id;
	DepotSubmitFile file = MakeSubmitFile("Big.bin", EFileAction::Add, ChangeId{}, &big);
	file.Type = FileType::Default(EFileTypeBase::Binary);
	const DepotSubmitPlan plan = MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&file, 1), "Big");

	DepotResult<DepotBeginResult> unopened = depot.BeginSubmit(plan);
	REQUIRE_FALSE(unopened.has_value());
	CHECK(unopened.error().Code() == EErrorCode::NotOpened);
	REQUIRE(unopened.error().Paths().Size() == 1);
	CHECK(CountRows(depot, "Contents") == 0);

	Array<DepotAddFile> adds;
	adds.PushBack(DepotAddFile{"Big.bin", FileType::Default(EFileTypeBase::Binary)});
	REQUIRE(depot.OpenForAdd(fixture.Workspace, fixture.Admin, adds).has_value());

	DepotSubmitFile gapped = file;
	gapped.Chunks[1].Offset = 101;
	CHECK(depot.BeginSubmit(MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&gapped, 1), "Gap")).error().Code() == EErrorCode::InvalidArgument);

	DepotSubmitFile no_chunks = file;
	no_chunks.Chunks.Clear();
	CHECK(depot.BeginSubmit(MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&no_chunks, 1), "None")).error().Code() == EErrorCode::InvalidArgument);

	DepotResult<DepotBeginResult> begun = depot.BeginSubmit(plan);
	REQUIRE(begun.has_value());
	REQUIRE(begun->MissingChunks.Size() == 2);
	CHECK(CountRows(depot, "ContentChunks") == 2);

	DepotResult<DepotCommitResult> early =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE_FALSE(early.has_value());
	CHECK(early.error().Code() == EErrorCode::MissingChunks);

	DepotChunk one;
	one.Hash = big.Chunks[0].Hash;
	one.Size = 100;
	REQUIRE(depot.RecordStagedChunks(Span<const DepotChunk>(&one, 1), Depot::NowSeconds()).has_value());
	DepotResult<DepotBeginResult> resumed = depot.BeginSubmit(plan);
	REQUIRE(resumed.has_value());
	REQUIRE(resumed->MissingChunks.Size() == 1);
	CHECK(resumed->MissingChunks[0] == big.Chunks[1].Hash);

	Array<ContentHash> missing;
	const ContentHash both_chunks[] = {big.Chunks[0].Hash, big.Chunks[1].Hash};
	REQUIRE(depot.FindMissingChunks(both_chunks, missing).has_value());
	REQUIRE(missing.Size() == 1);
	CHECK(missing[0] == big.Chunks[1].Hash);

	REQUIRE(StageMissingChunks(depot, *resumed, plan.Files).has_value());
	CHECK(CountRows(depot, "Chunks WHERE StagedTime IS NOT NULL") == 2);

	DepotResult<DepotCommitResult> unverified =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE_FALSE(unverified.has_value());
	CHECK(unverified.error().Code() == EErrorCode::ContentMismatch);

	Array<ContentHash> known;
	REQUIRE(depot.FindKnownContents(Span<const ContentHash>(&big.Id, 1), known).has_value());
	CHECK(known.IsEmpty());

	Array<ChunkedContent> to_verify;
	REQUIRE(depot
	            .ForEachUnverifiedContent(
					plan.SubmitKey,
					[&](const ChunkedContent& content) -> Result<> {
						to_verify.PushBack(content);

						return {};
					})
	            .has_value());
	REQUIRE(to_verify.Size() == 1);
	CHECK(to_verify[0].Id == big.Id);
	REQUIRE(to_verify[0].Chunks.Size() == 2);

	REQUIRE(depot.SetContentVerified(big.Id, false).has_value());
	CHECK(CountRows(depot, "Contents") == 0);
	CHECK(CountRows(depot, "ContentChunks") == 0);
	CHECK(depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange).error().Code() == EErrorCode::ContentMismatch);

	DepotResult<DepotBeginResult> resent = depot.BeginSubmit(plan);
	REQUIRE(resent.has_value());
	CHECK(resent->MissingChunks.IsEmpty());
	REQUIRE(depot.SetContentVerified(big.Id, true).has_value());
	REQUIRE(depot.FindKnownContents(Span<const ContentHash>(&big.Id, 1), known).has_value());
	CHECK(known.Size() == 1);

	DepotResult<DepotCommitResult> committed =
		depot.CommitSubmit(fixture.Workspace, fixture.Admin, plan.SubmitKey, Depot::kDefaultPendingChange);
	REQUIRE(committed.has_value());
	CHECK(CountRows(depot, "Chunks WHERE StagedTime IS NOT NULL") == 0);

	Array<ChunkedContent> lists;
	REQUIRE(depot
	            .ForEachChunkList(
					Span<const ContentHash>(&big.Id, 1),
					[&](const ChunkedContent& content) -> Result<> {
						lists.PushBack(content);

						return {};
					})
	            .has_value());
	REQUIRE(lists.Size() == 1);
	REQUIRE(lists[0].Chunks.Size() == 2);
	CHECK(lists[0].Chunks[1] == big.Chunks[1]);

	const ContentHash unknown = MakeTestContent("nothing", 1).Id;
	CHECK(depot.ForEachChunkList(Span<const ContentHash>(&unknown, 1), [](const ChunkedContent&) -> Result<> {
				   return {};
			   })
	          .error()
	          .Code() == EErrorCode::NotFound);
}

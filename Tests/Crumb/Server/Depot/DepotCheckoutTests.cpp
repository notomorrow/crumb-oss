// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "DepotTestSupport.hpp"

#include <atomic>
#include <iterator>
#include <thread>
#include <utility>

using namespace CR;

namespace {


struct TwoUserFixture : DepotFixture
{
	UserId Bob = {};
	WorkspaceId BobWorkspace = {};

	DepotResult<> SetUpTwo()
	{
		CR_TRY(SetUp());
		CR_TRY_ASSIGN(Bob, Store.CreateUser("bob", ""));
		CR_TRY_ASSIGN(const DepotWorkspace workspace, MakeWorkspace("bob-pc", Bob));
		BobWorkspace = workspace.Id;

		return {};
	}
};


DepotResult<Array<DepotOpenedFile>> OpenExisting(
	Depot& depot,
	WorkspaceId workspace,
	UserId user,
	EFileAction action,
	std::initializer_list<const char*> paths,
	ChangeId have_change,
	PendingChangeId change = Depot::kDefaultPendingChange)
{
	Array<DepotOpenFile> files;

	for (const char* path : paths)
	{
		DepotOpenFile& file = files.EmplaceBack();
		file.Path = path;
		file.HaveChange = have_change;
	}

	return depot.OpenFiles(workspace, user, change, action, files);
}


DepotResult<ChangeId> AddTyped(Depot& depot, WorkspaceId workspace, UserId user, std::initializer_list<const char*> paths, FileType type)
{
	Array<DepotAddFile> adds;
	Array<String> path_texts;

	for (const char* path : paths)
	{
		adds.PushBack(DepotAddFile{path, type});
		path_texts.EmplaceBack(path);
	}

	CR_TRY(depot.OpenForAdd(workspace, user, adds));
	Array<DepotSubmitFile> files;
	MakeAddFiles(path_texts, 1, ChangeId{}, files);

	for (DepotSubmitFile& file : files)
	{
		file.Type = type;
	}

	return RunSubmit(depot, MakePlan(workspace, user, files, "Add typed"));
}


DepotResult<ChangeId> SubmitOne(Depot& depot, WorkspaceId workspace, UserId user, const DepotSubmitFile& file)
{
	return RunSubmit(depot, MakePlan(workspace, user, Span<const DepotSubmitFile>(&file, 1), "One file"));
}


EErrorCode BeginCode(Depot& depot, WorkspaceId workspace, UserId user, const DepotSubmitFile& file)
{
	DepotResult<DepotBeginResult> begun = depot.BeginSubmit(MakePlan(workspace, user, Span<const DepotSubmitFile>(&file, 1), "Try"));

	return begun.has_value() ? EErrorCode::None : begun.error().Code();
}


DepotOpenedFile FindOpened(Depot& depot, WorkspaceId workspace, StringView path)
{
	DepotOpenedFile found;
	(void)depot.ForEachOpened(workspace, [&](const DepotOpenedFile& file) -> Result<> {
		if (file.Path.View() == path)
		{
			found = file;
		}

		return {};
	});

	return found;
}


PathPattern Pattern(const char* text)
{
	return *PathPattern::Parse(text);
}

String JoinPaths(const Array<String>& paths)
{
	String text;

	for (const String& path : paths)
	{
		text.Append(Format("{}{}", text.IsEmpty() ? "" : " ", path).View());
	}

	return text;
}

} // namespace

TEST_CASE("Depot: two workspaces edit one text file, and the second resolves after sync and submits")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUpTwo().has_value());
	Depot& depot = fixture.Store;

	const String paths[] = {"Doc.txt"};
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add") == ChangeId{1}));

	DepotResult<Array<DepotOpenedFile>> admin_open = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"doc.TXT"}, ChangeId{1});
	REQUIRE(admin_open.has_value());
	REQUIRE(admin_open->Size() == 1);
	CHECK((*admin_open)[0].Path == "Doc.txt");
	CHECK((*admin_open)[0].Action == EFileAction::Edit);
	CHECK((*admin_open)[0].BaseChange == ChangeId{1});
	CHECK((*admin_open)[0].Type == FileType::Default(EFileTypeBase::Text));
	CHECK_FALSE((*admin_open)[0].bLocked);

	DepotResult<Array<DepotOpenedFile>> bob_open = OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"Doc.txt"}, ChangeId{1});
	REQUIRE(bob_open.has_value());
	DepotResult<Array<DepotOpenedFile>> reopen = OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"Doc.txt"}, ChangeId{1});
	REQUIRE(reopen.has_value());
	REQUIRE(reopen->Size() == 1);
	CHECK((*reopen)[0].BaseChange == ChangeId{1});
	DepotResult<Array<DepotOpenedFile>> other_action = OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Delete, {"Doc.txt"}, ChangeId{1});
	REQUIRE_FALSE(other_action.has_value());
	CHECK(other_action.error().Code() == EErrorCode::InvalidArgument);
	CHECK(CountRows(depot, "Opened") == 2);

	const ChunkedContent admin_edit = MakeTestContent("Doc.txt", 2);
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, MakeSubmitFile("Doc.txt", EFileAction::Edit, ChangeId{1}, &admin_edit)) == ChangeId{2}));

	const ChunkedContent bob_edit = MakeTestContent("Doc.txt", 3);
	DepotSubmitFile stale = MakeSubmitFile("Doc.txt", EFileAction::Edit, ChangeId{1}, &bob_edit);
	DepotResult<DepotBeginResult> refused = depot.BeginSubmit(MakePlan(fixture.BobWorkspace, fixture.Bob, Span<const DepotSubmitFile>(&stale, 1), "Bob"));
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::OutOfDate);
	CHECK(JoinPaths(refused.error().Paths()) == "Doc.txt");

	const String synced[] = {"Doc.txt", "Untouched.txt"};
	DepotResult<Array<DepotOpenedFile>> marked = depot.MarkNeedsResolve(fixture.BobWorkspace, fixture.Bob, synced, ChangeId{2});
	REQUIRE(marked.has_value());
	REQUIRE(marked->Size() == 1);
	CHECK((*marked)[0].Path == "Doc.txt");
	CHECK((*marked)[0].BaseChange == ChangeId{1});
	CHECK((*marked)[0].HeadChange == ChangeId{2});
	CHECK((*marked)[0].bNeedsResolve);
	CHECK(FindOpened(depot, fixture.BobWorkspace, "Doc.txt").bNeedsResolve);
	CHECK(depot.MarkNeedsResolve(fixture.BobWorkspace, fixture.Bob, synced, ChangeId{3}).error().Code() == EErrorCode::NotFound);
	CHECK(BeginCode(depot, fixture.BobWorkspace, fixture.Bob, stale) == EErrorCode::NeedsResolve);

	CHECK(depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Doc.txt", ChangeId{0}, EDepotResolveHow::Merged).error().Code() == EErrorCode::NotFound);
	CHECK(depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Doc.txt", ChangeId{9}, EDepotResolveHow::Merged).error().Code() == EErrorCode::NotFound);
	CHECK(depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Doc.txt", ChangeId{2}, EDepotResolveHow::None).error().Code() == EErrorCode::InvalidArgument);
	CHECK(depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Nope.txt", ChangeId{2}, EDepotResolveHow::Merged).error().Code() == EErrorCode::NotOpened);
	DepotResult<DepotOpenedFile> resolved = depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Doc.txt", ChangeId{2}, EDepotResolveHow::Merged);
	REQUIRE(resolved.has_value());
	CHECK(resolved->BaseChange == ChangeId{2});
	CHECK_FALSE(resolved->bNeedsResolve);
	CHECK(BeginCode(depot, fixture.BobWorkspace, fixture.Bob, stale) == EErrorCode::OutOfDate);
	CHECK(depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Doc.txt", ChangeId{2}, EDepotResolveHow::Merged)->BaseChange == ChangeId{2});

	REQUIRE(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Doc.txt"}, ChangeId{2}).has_value());
	const ChunkedContent admin_again = MakeTestContent("Doc.txt", 4);
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, MakeSubmitFile("Doc.txt", EFileAction::Edit, ChangeId{2}, &admin_again)) == ChangeId{3}));
	const DepotSubmitFile behind_again = MakeSubmitFile("Doc.txt", EFileAction::Edit, ChangeId{2}, &bob_edit);
	CHECK(BeginCode(depot, fixture.BobWorkspace, fixture.Bob, behind_again) == EErrorCode::OutOfDate);

	REQUIRE(depot.MarkNeedsResolve(fixture.BobWorkspace, fixture.Bob, synced, ChangeId{3})->Size() == 1);
	REQUIRE(depot.RecordResolve(fixture.BobWorkspace, fixture.Bob, "Doc.txt", ChangeId{3}, EDepotResolveHow::Yours).has_value());
	DepotResult<ChangeId> bob_change = SubmitOne(depot, fixture.BobWorkspace, fixture.Bob, MakeSubmitFile("Doc.txt", EFileAction::Edit, ChangeId{3}, &bob_edit));
	REQUIRE(bob_change.has_value());
	CHECK(*bob_change == ChangeId{4});
	CHECK(DescribeState(depot, fixture.Main, {}) == "Doc.txt@4");
	CHECK(CountRows(depot, "Opened") == 0);

	DepotResult<Array<DepotLogEntry>> log = depot.GetFileLog(fixture.Main, "Doc.txt", Depot::kAllRows);
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 4);
	CHECK((*log)[0].Revision.Number == 4);
	CHECK((*log)[0].Revision.Content == bob_edit.Id);
	CHECK((*log)[0].Change.UserName == "bob");
	CHECK((*log)[1].Revision.Number == 3);
	CHECK((*log)[3].Revision.Number == 1);
}

TEST_CASE("Depot: an exclusive file opens in one workspace at a time, only at head, until revert or submit")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUpTwo().has_value());
	Depot& depot = fixture.Store;
	const FileType binary = FileType::Default(EFileTypeBase::Binary);
	REQUIRE(binary.HasFlag(EFileTypeFlags::Exclusive));
	REQUIRE((AddTyped(depot, fixture.Workspace, fixture.Admin, {"Hero.level", "Other.txt"}, binary) == ChangeId{1}));

	DepotResult<Array<DepotOpenedFile>> admin_open = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Hero.level"}, ChangeId{1});
	REQUIRE(admin_open.has_value());
	CHECK((*admin_open)[0].bLocked);
	CHECK(CountRows(depot, "Locks") == 1);
	const ChunkedContent edited = MakeTestContent("Hero.level", 2);
	DepotSubmitFile edit = MakeSubmitFile("Hero.level", EFileAction::Edit, ChangeId{1}, &edited);
	edit.Type = binary;
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, edit) == ChangeId{2}));
	CHECK(CountRows(depot, "Locks") == 0);
	CHECK_FALSE(depot.FindLock(fixture.Main, "Hero.level")->HasValue());

	DepotResult<Array<DepotOpenedFile>> behind = OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"Hero.level"}, ChangeId{1});
	REQUIRE(behind.has_value());
	REQUIRE(behind->Size() == 1);
	CHECK((*behind)[0].Refusal == EErrorCode::OutOfDate);
	CHECK((*behind)[0].HeadChange == ChangeId{2});
	CHECK((*behind)[0].BaseChange == ChangeId{1});
	CHECK(CountRows(depot, "Locks") == 0);
	CHECK(CountRows(depot, "Opened") == 0);

	DepotResult<Array<DepotOpenedFile>> bob_open = OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"Hero.level"}, ChangeId{2});
	REQUIRE(bob_open.has_value());
	CHECK((*bob_open)[0].bLocked);
	CHECK(FindOpened(depot, fixture.BobWorkspace, "Hero.level").bLocked);
	DepotResult<Optional<DepotLockHolder>> holder = depot.FindLock(fixture.Main, "hero.LEVEL");
	REQUIRE(holder.has_value());
	REQUIRE(holder->HasValue());
	CHECK((*holder)->WorkspaceName == "bob-pc");
	CHECK((*holder)->UserName == "bob");
	CHECK((*holder)->Path == "Hero.level");

	const DepotOpenedFile listed = FindOpened(depot, fixture.BobWorkspace, "Hero.level");
	CHECK(listed.LockWorkspaceName == "bob-pc");
	CHECK(listed.LockUserName == "bob");
	CHECK(listed.LockTime > 0);
	CHECK(listed.HeadChange == ChangeId{2});

	for (const ChangeId have : {ChangeId{2}, ChangeId{1}})
	{
		DepotResult<Array<DepotOpenedFile>> locked = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Delete, {"Hero.level", "Other.txt"}, have);
		REQUIRE(locked.has_value());
		REQUIRE(locked->Size() == 2);
		const DepotOpenedFile& named = (*locked)[0];
		CHECK(named.Refusal == EErrorCode::LockedByOther);
		CHECK(named.Path == "Hero.level");
		CHECK(named.LockWorkspaceName == "bob-pc");
		CHECK(named.LockUserName == "bob");
		CHECK(named.LockTime > 0);
		CHECK_FALSE((*locked)[1].IsRefused());
		CHECK((*locked)[1].Action == EFileAction::Delete);
		const PathPattern other = Pattern("Other.txt");
		REQUIRE(depot.RevertOpened(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&other, 1))->Size() == 1);
	}

	CHECK(FindOpened(depot, fixture.Workspace, "Hero.level").Path.IsEmpty());

	const PathPattern everything = *PathPattern::Parse("...");
	DepotResult<Array<DepotRevertedFile>> reverted = depot.RevertOpened(fixture.BobWorkspace, fixture.Bob, Span<const PathPattern>(&everything, 1));
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Size() == 1);
	CHECK((*reverted)[0].File.Action == EFileAction::Edit);
	CHECK((*reverted)[0].File.BaseChange == ChangeId{2});
	CHECK((*reverted)[0].bLockReleased);
	CHECK(CountRows(depot, "Locks") == 0);

	DepotResult<Array<DepotOpenedFile>> admin_delete = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Delete, {"Hero.level"}, ChangeId{2});
	REQUIRE(admin_delete.has_value());
	CHECK((*admin_delete)[0].bLocked);
	DepotSubmitFile removal = MakeSubmitFile("Hero.level", EFileAction::Delete, ChangeId{2}, nullptr);
	removal.Type = binary;
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, removal) == ChangeId{3}));
	CHECK(CountRows(depot, "Locks") == 0);
	CHECK(DescribeState(depot, fixture.Main, {}) == "Other.txt@1");
}

TEST_CASE("Depot: eight workspaces racing to open one exclusive file leave exactly one holder")
{
	constexpr size_t kRacers = 8;
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	REQUIRE((AddTyped(depot, fixture.Workspace, fixture.Admin, {"Shared.level"}, FileType::Default(EFileTypeBase::Binary)) == ChangeId{1}));

	Array<WorkspaceId> workspaces;

	for (size_t index = 0; index < kRacers; ++index)
	{
		DepotResult<DepotWorkspace> workspace = fixture.MakeWorkspace(Format("racer-{}", index).View(), fixture.Admin);
		REQUIRE(workspace.has_value());
		workspaces.PushBack(workspace->Id);
	}

	std::atomic<uint32> winners = 0;
	std::atomic<uint32> locked_out = 0;
	std::atomic<uint32> other = 0;
	Array<std::thread> threads;

	for (size_t index = 0; index < kRacers; ++index)
	{
		threads.EmplaceBack([&, index]() {
			DepotResult<Array<DepotOpenedFile>> opened = OpenExisting(depot, workspaces[index], fixture.Admin, EFileAction::Edit, {"Shared.level"}, ChangeId{1});

			if (opened.has_value() && opened->Size() == 1 && !(*opened)[0].IsRefused())
			{
				++winners;
			}
			else if (opened.has_value() && opened->Size() == 1 && (*opened)[0].Refusal == EErrorCode::LockedByOther && (*opened)[0].LockWorkspaceName.View().StartsWith("racer-"))
			{
				++locked_out;
			}
			else
			{
				++other;
			}
		});
	}

	for (std::thread& thread : threads)
	{
		thread.join();
	}

	CHECK(winners.load() == 1);
	CHECK(locked_out.load() == kRacers - 1);
	CHECK(other.load() == 0);
	CHECK(CountRows(depot, "Locks") == 1);
	CHECK(CountRows(depot, "Opened") == 1);
}

TEST_CASE("Depot: locks on opened files are broken by force only by their owner elsewhere or an administrator")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUpTwo().has_value());
	Depot& depot = fixture.Store;
	const String paths[] = {"A.txt", "B.txt", "C.bin"};
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add") == ChangeId{1}));
	DepotResult<DepotWorkspace> laptop = fixture.MakeWorkspace("bob-laptop", fixture.Bob);
	REQUIRE(laptop.has_value());
	DepotResult<UserId> carol = depot.CreateUser("carol", "");
	REQUIRE(carol.has_value());
	DepotResult<DepotWorkspace> carol_pc = fixture.MakeWorkspace("carol-pc", *carol);
	REQUIRE(carol_pc.has_value());

	CHECK(*depot.IsAdministrator(fixture.Admin));
	CHECK_FALSE(*depot.IsAdministrator(fixture.Bob));
	CHECK(depot.IsAdministrator(UserId{99}).error().Code() == EErrorCode::NotFound);

	const PathPattern a_path = Pattern("A.txt");
	const PathPattern b_path = Pattern("b.TXT");
	const PathPattern c_path = Pattern("C.bin");
	const Span<const PathPattern> only_a(&a_path, 1);
	const Span<const PathPattern> only_b(&b_path, 1);

	REQUIRE(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"A.txt"}, ChangeId{1}).has_value());
	REQUIRE(OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"A.txt", "B.txt"}, ChangeId{1}).has_value());
	CHECK(depot.LockFiles(fixture.BobWorkspace, fixture.Bob, Span<const PathPattern>(&c_path, 1))->IsEmpty());
	DepotResult<Array<DepotOpenedFile>> locked = depot.LockFiles(fixture.BobWorkspace, fixture.Bob, only_a);
	REQUIRE(locked.has_value());
	REQUIRE(locked->Size() == 1);
	CHECK((*locked)[0].bLocked);
	CHECK_FALSE((*locked)[0].IsRefused());
	CHECK((*locked)[0].LockWorkspaceName == "bob-pc");
	CHECK(depot.LockFiles(fixture.BobWorkspace, fixture.Bob, only_a)->Size() == 1);
	CHECK(CountRows(depot, "Locks") == 1);

	DepotResult<Array<DepotOpenedFile>> admin_lock = depot.LockFiles(fixture.Workspace, fixture.Admin, only_a);
	REQUIRE(admin_lock.has_value());
	REQUIRE(admin_lock->Size() == 1);
	CHECK((*admin_lock)[0].Refusal == EErrorCode::LockedByOther);
	CHECK((*admin_lock)[0].LockUserName == "bob");
	DepotResult<Array<DepotOpenedFile>> carol_open = OpenExisting(depot, carol_pc->Id, *carol, EFileAction::Edit, {"A.txt"}, ChangeId{1});
	REQUIRE(carol_open.has_value());
	CHECK((*carol_open)[0].Refusal == EErrorCode::LockedByOther);
	CHECK(FindOpened(depot, carol_pc->Id, "A.txt").Path.IsEmpty());

	const ChunkedContent admin_edit = MakeTestContent("A.txt", 2);
	const DepotSubmitFile admin_file = MakeSubmitFile("A.txt", EFileAction::Edit, ChangeId{1}, &admin_edit);
	DepotResult<DepotBeginResult> blocked = depot.BeginSubmit(MakePlan(fixture.Workspace, fixture.Admin, Span<const DepotSubmitFile>(&admin_file, 1), "Admin"));
	REQUIRE_FALSE(blocked.has_value());
	CHECK(blocked.error().Code() == EErrorCode::LockedByOther);
	REQUIRE(blocked.error().LockHolders().Size() == 1);
	CHECK(blocked.error().LockHolders()[0].WorkspaceName == "bob-pc");
	CHECK(JoinPaths(blocked.error().Paths()) == "A.txt");

	DepotResult<DepotUnlockResult> skipped = depot.UnlockFiles(carol_pc->Id, *carol, only_a, false);
	REQUIRE(skipped.has_value());
	CHECK(skipped->Unlocked.IsEmpty());
	CHECK(skipped->Broken.IsEmpty());
	CHECK(depot.UnlockFiles(carol_pc->Id, *carol, only_a, true).error().Code() == EErrorCode::PermissionDenied);
	CHECK(CountRows(depot, "Locks") == 1);
	CHECK(depot.UnlockFiles(laptop->Id, fixture.Bob, only_a, false)->Broken.IsEmpty());

	DepotResult<DepotUnlockResult> by_owner = depot.UnlockFiles(laptop->Id, fixture.Bob, only_a, true);
	REQUIRE(by_owner.has_value());
	REQUIRE(by_owner->Broken.Size() == 1);
	const DepotBrokenOpen& broken = by_owner->Broken[0];
	CHECK(broken.File.Path == "A.txt");
	CHECK(broken.File.Action == EFileAction::Edit);
	CHECK(broken.File.BaseChange == ChangeId{1});
	CHECK(broken.File.Type == FileType::Default(EFileTypeBase::Text));
	CHECK(broken.File.LockWorkspaceName == "bob-pc");
	CHECK(broken.File.LockTime > 0);
	CHECK(broken.Holder.WorkspaceName == "bob-pc");
	CHECK(broken.Holder.UserName == "bob");
	CHECK(broken.Holder.Workspace == fixture.BobWorkspace);
	CHECK(FindOpened(depot, fixture.BobWorkspace, "A.txt").Path.IsEmpty());
	CHECK(FindOpened(depot, fixture.BobWorkspace, "B.txt").Path == "B.txt");
	CHECK(CountRows(depot, "Locks") == 0);
	CHECK(depot.UnlockFiles(laptop->Id, fixture.Bob, only_a, true)->Broken.IsEmpty());
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, admin_file) == ChangeId{2}));

	REQUIRE(depot.LockFiles(fixture.BobWorkspace, fixture.Bob, only_b).has_value());
	DepotResult<DepotUnlockResult> by_admin = depot.UnlockFiles(fixture.Workspace, fixture.Admin, only_b, true);
	REQUIRE(by_admin.has_value());
	REQUIRE(by_admin->Broken.Size() == 1);
	CHECK(by_admin->Broken[0].Holder.UserName == "bob");
	CHECK(CountRows(depot, "Opened") == 0);

	REQUIRE(OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"B.txt"}, ChangeId{2}).has_value());
	REQUIRE(depot.LockFiles(fixture.BobWorkspace, fixture.Bob, only_b).has_value());
	DepotResult<DepotUnlockResult> own = depot.UnlockFiles(fixture.BobWorkspace, fixture.Bob, only_b, false);
	REQUIRE(own.has_value());
	REQUIRE(own->Unlocked.Size() == 1);
	CHECK(own->Unlocked[0].Path == "B.txt");
	CHECK_FALSE(own->Unlocked[0].bLocked);
	CHECK(own->Broken.IsEmpty());
	CHECK(CountRows(depot, "Locks") == 0);

	const DepotAddFile added{"New.txt", FileType::Default(EFileTypeBase::Text)};
	REQUIRE(depot.OpenForAdd(fixture.BobWorkspace, fixture.Bob, Span<const DepotAddFile>(&added, 1)).has_value());
	const PathPattern new_path = Pattern("New.txt");
	DepotResult<Array<DepotOpenedFile>> add_lock = depot.LockFiles(fixture.BobWorkspace, fixture.Bob, Span<const PathPattern>(&new_path, 1));
	REQUIRE(add_lock.has_value());
	REQUIRE(add_lock->Size() == 1);
	CHECK((*add_lock)[0].Refusal == EErrorCode::NotFound);

	DepotResult<Array<DepotOpenedFile>> retyped = depot.ReopenFiles(fixture.BobWorkspace, fixture.Bob, only_b, {}, FileType::Default(EFileTypeBase::Binary));
	REQUIRE(retyped.has_value());
	REQUIRE(retyped->Size() == 1);
	CHECK((*retyped)[0].bLocked);
	DepotResult<DepotUnlockResult> kept = depot.UnlockFiles(fixture.BobWorkspace, fixture.Bob, only_b, true);
	REQUIRE(kept.has_value());
	CHECK(kept->Unlocked.IsEmpty());
	CHECK(CountRows(depot, "Locks") == 1);

	REQUIRE(depot.DisableUser(fixture.Bob).has_value());
	CHECK(depot.GetUser(fixture.Bob)->State == EUserState::Disabled);
	CHECK(depot.DisableUser(UserId{99}).error().Code() == EErrorCode::NotFound);
	REQUIRE(depot.SetUserState(fixture.Bob, EUserState::Active).has_value());
}

TEST_CASE("Depot: edit and delete need the file at the workspace's change, and a deleted file is added again")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	const String paths[] = {"Config.cdf", "Other.txt"};
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add") == ChangeId{1}));

	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Missing.txt"}, ChangeId{1}).error().Code() == EErrorCode::NotFound);
	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Config.cdf"}, ChangeId{0}).error().Code() == EErrorCode::NotFound);
	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Config.cdf"}, ChangeId{7}).error().Code() == EErrorCode::NotFound);
	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::MoveAdd, {"Config.cdf"}, ChangeId{1}).error().Code() == EErrorCode::InvalidArgument);
	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Config.cdf"}, ChangeId{1}, PendingChangeId{5}).error().Code() == EErrorCode::NotFound);

	DepotResult<Array<DepotOpenedFile>> mixed = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Other.txt", "Gone.txt", "Lost.txt"}, ChangeId{1});
	REQUIRE_FALSE(mixed.has_value());
	CHECK(mixed.error().Code() == EErrorCode::NotFound);
	CHECK(JoinPaths(mixed.error().Paths()) == "Gone.txt Lost.txt");
	CHECK(CountRows(depot, "Opened") == 0);

	Array<DepotOpenFile> retype;
	DepotOpenFile& binary = retype.EmplaceBack();
	binary.Path = "Other.txt";
	binary.HaveChange = ChangeId{1};
	binary.Type = FileType::Default(EFileTypeBase::Binary);
	binary.bTypeFromUser = true;
	DepotResult<Array<DepotOpenedFile>> typed = depot.OpenFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, EFileAction::Edit, retype);
	REQUIRE(typed.has_value());
	CHECK((*typed)[0].Type == FileType::Default(EFileTypeBase::Binary));
	CHECK((*typed)[0].bLocked);

	DepotResult<Array<DepotOpenedFile>> deleting = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Delete, {"Config.cdf"}, ChangeId{1});
	REQUIRE(deleting.has_value());
	CHECK((*deleting)[0].Action == EFileAction::Delete);
	CHECK((*deleting)[0].BaseChange == ChangeId{1});
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, MakeSubmitFile("Config.cdf", EFileAction::Delete, ChangeId{1}, nullptr)) == ChangeId{2}));
	CHECK(DescribeState(depot, fixture.Main, {}) == "Other.txt@1");
	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Config.cdf"}, ChangeId{2}).error().Code() == EErrorCode::NotFound);

	DepotResult<Array<DepotOpenedFile>> old_copy = OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Config.cdf"}, ChangeId{1});
	REQUIRE(old_copy.has_value());
	const ChunkedContent late = MakeTestContent("Config.cdf", 9);
	const DepotSubmitFile late_edit = MakeSubmitFile("Config.cdf", EFileAction::Edit, ChangeId{1}, &late);
	CHECK(BeginCode(depot, fixture.Workspace, fixture.Admin, late_edit) == EErrorCode::OutOfDate);
	const String config[] = {"Config.cdf"};
	REQUIRE(depot.MarkNeedsResolve(fixture.Workspace, fixture.Admin, config, ChangeId{2})->Size() == 1);
	CHECK(BeginCode(depot, fixture.Workspace, fixture.Admin, late_edit) == EErrorCode::NeedsResolve);
	CHECK(depot.RecordResolve(fixture.Workspace, fixture.Admin, "Config.cdf", ChangeId{2}, EDepotResolveHow::Theirs).error().Code() == EErrorCode::InvalidArgument);
	const PathPattern config_pattern = *PathPattern::Parse("Config.cdf");
	REQUIRE(depot.RevertOpened(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&config_pattern, 1))->Size() == 1);

	Array<DepotOpenFile> again;
	DepotOpenFile& readd = again.EmplaceBack();
	readd.Path = "config.CDF";
	readd.Type = FileType::Default(EFileTypeBase::Text);
	DepotResult<Array<DepotOpenedFile>> added = depot.OpenFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, EFileAction::Add, again);
	REQUIRE(added.has_value());
	CHECK((*added)[0].BaseChange == ChangeId{2});
	const ChunkedContent readded = MakeTestContent("config.CDF", 3);
	REQUIRE((SubmitOne(depot, fixture.Workspace, fixture.Admin, MakeSubmitFile("config.CDF", EFileAction::Add, ChangeId{2}, &readded)) == ChangeId{3}));
	DepotResult<Array<DepotLogEntry>> log = depot.GetFileLog(fixture.Main, "Config.cdf", Depot::kAllRows);
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 3);
	CHECK((*log)[0].Revision.Number == 3);
	CHECK((*log)[0].Revision.Action == EFileAction::Add);
	CHECK((*log)[0].Revision.Path == "config.CDF");
	CHECK((*log)[1].Revision.Action == EFileAction::Delete);
	CHECK(CountRows(depot, "Files") == 2);
}

TEST_CASE("Depot: a move opens both sides or neither, reverts as a pair and submits as one change")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	const String paths[] = {"Src/A.txt", "Other.txt"};
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add") == ChangeId{1}));
	const ChunkedContent original = MakeTestContent("Src/A.txt", 1);

	Array<DepotMoveFile> bad;
	bad.PushBack(DepotMoveFile{"Src/A.txt", "Dst/A.txt", ChangeId{1}, FileType(), false});
	bad.PushBack(DepotMoveFile{"Other.txt", "SRC", ChangeId{1}, FileType(), false});
	DepotResult<Array<DepotMovedFile>> refused = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, bad);
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::AlreadyExists);
	CHECK(CountRows(depot, "Opened") == 0);

	Array<DepotMoveFile> twice;
	twice.PushBack(DepotMoveFile{"Src/A.txt", "Dst/A.txt", ChangeId{1}, FileType(), false});
	twice.PushBack(DepotMoveFile{"Other.txt", "dst/a.txt", ChangeId{1}, FileType(), false});
	CHECK(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, twice).error().Code() == EErrorCode::InvalidArgument);

	const DepotMoveFile move{"Src/A.txt", "Dst/A.txt", ChangeId{1}, FileType(), false};
	DepotResult<Array<DepotMovedFile>> moved = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&move, 1));
	REQUIRE(moved.has_value());
	REQUIRE(moved->Size() == 1);
	const DepotMovedFile& pair = (*moved)[0];
	REQUIRE(pair.bSourceOpened);
	CHECK(pair.Source.Path == "Src/A.txt");
	CHECK(pair.Source.Action == EFileAction::MoveDelete);
	CHECK(pair.Source.BaseChange == ChangeId{1});
	CHECK(pair.Source.HeadChange == ChangeId{1});
	CHECK(pair.Source.MoveTarget == "Dst/A.txt");
	CHECK(pair.Target.Path == "Dst/A.txt");
	CHECK(pair.Target.Action == EFileAction::MoveAdd);
	CHECK(pair.Target.MoveSource == "Src/A.txt");
	CHECK(pair.Target.HeadChange == ChangeId{});
	CHECK(pair.Target.Type == FileType::Default(EFileTypeBase::Text));
	DepotResult<Array<DepotMovedFile>> resent = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&move, 1));
	REQUIRE(resent.has_value());
	REQUIRE(resent->Size() == 1);
	CHECK((*resent)[0].bSourceOpened);
	CHECK((*resent)[0].Target.Path == "Dst/A.txt");

	const DepotMoveFile again{"Dst/A.txt", "Elsewhere/A.txt", ChangeId{}, FileType(), false};
	DepotResult<Array<DepotMovedFile>> retargeted = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&again, 1));
	REQUIRE(retargeted.has_value());
	CHECK((*retargeted)[0].Target.Path == "Elsewhere/A.txt");
	CHECK((*retargeted)[0].Target.MoveSource == "Src/A.txt");
	CHECK((*retargeted)[0].Source.MoveTarget == "Elsewhere/A.txt");
	CHECK(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&again, 1))->Size() == 1);
	CHECK(CountRows(depot, "Opened") == 2);
	const DepotMoveFile back{"Elsewhere/A.txt", "src/a.txt", ChangeId{}, FileType(), false};
	CHECK(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&back, 1)).error().Code() == EErrorCode::InvalidArgument);
	const DepotMoveFile home{"Elsewhere/A.txt", "Dst/A.txt", ChangeId{}, FileType(), false};
	REQUIRE(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&home, 1)).has_value());
	CHECK(CountRows(depot, "Opened") == 2);
	CHECK(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Src/A.txt"}, ChangeId{1}).error().Code() == EErrorCode::InvalidArgument);

	CHECK(CountRows(depot, "Opened") == 2);
	const PathPattern target_pattern = *PathPattern::Parse("Dst/A.txt");
	DepotResult<Array<DepotRevertedFile>> reverted = depot.RevertOpened(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&target_pattern, 1));
	REQUIRE(reverted.has_value());
	CHECK(reverted->Size() == 2);
	CHECK(CountRows(depot, "Opened") == 0);

	REQUIRE(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&move, 1)).has_value());
	DepotSubmitFile move_add = MakeSubmitFile("Dst/A.txt", EFileAction::MoveAdd, ChangeId{}, nullptr);
	move_add.MoveSource = "Src/A.txt";
	const DepotSubmitFile move_delete = MakeSubmitFile("Src/A.txt", EFileAction::MoveDelete, ChangeId{1}, nullptr);
	CHECK(BeginCode(depot, fixture.Workspace, fixture.Admin, move_add) == EErrorCode::InvalidArgument);
	CHECK(BeginCode(depot, fixture.Workspace, fixture.Admin, move_delete) == EErrorCode::InvalidArgument);

	const DepotSubmitFile both[] = {move_add, move_delete};
	DepotResult<ChangeId> change = RunSubmit(depot, MakePlan(fixture.Workspace, fixture.Admin, both, "Move"));
	REQUIRE(change.has_value());
	CHECK(*change == ChangeId{2});
	CHECK(DescribeState(depot, fixture.Main, {}) == "Dst/A.txt@2 Other.txt@1");
	CHECK(depot.ResolveRevision(fixture.Main, "Src/A.txt", RevisionHead{}).error().Code() == EErrorCode::NotFound);
	CHECK(CountRows(depot, "Opened") == 0);

	Array<DepotRevision> revisions;
	REQUIRE(depot.DescribeChange(ChangeId{2}, [&](const DepotRevision& revision) -> Result<> {
					 revisions.PushBack(revision);

					 return {};
				 })
	            .has_value());
	REQUIRE(revisions.Size() == 2);
	CHECK(revisions[0].Path == "Src/A.txt");
	CHECK(revisions[0].Action == EFileAction::MoveDelete);
	CHECK(revisions[0].Number == 2);
	CHECK(revisions[0].Content.IsZero());
	CHECK(revisions[1].Path == "Dst/A.txt");
	CHECK(revisions[1].Action == EFileAction::MoveAdd);
	CHECK(revisions[1].Number == 1);
	CHECK(revisions[1].Content == original.Id);
	CHECK(revisions[1].Size == original.Size);
	CHECK(CountRows(depot, Format("Revisions WHERE Change = 2 AND Action = 3 AND SourceFile = {}", std::to_underlying(revisions[0].File)).View()) == 1);

	REQUIRE(OpenExisting(depot, fixture.Workspace, fixture.Admin, EFileAction::Edit, {"Other.txt"}, ChangeId{1}).has_value());
	const DepotMoveFile edited_move{"Other.txt", "Renamed.txt", ChangeId{1}, FileType(), false};
	DepotResult<Array<DepotMovedFile>> converted = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&edited_move, 1));
	REQUIRE(converted.has_value());
	REQUIRE(converted->Size() == 1);
	CHECK((*converted)[0].Source.Action == EFileAction::MoveDelete);
	CHECK((*converted)[0].Source.BaseChange == ChangeId{1});
	CHECK(CountRows(depot, "Opened") == 2);
	const ChunkedContent renamed_content = MakeTestContent("Renamed.txt", 2);
	DepotSubmitFile renamed_add = MakeSubmitFile("Renamed.txt", EFileAction::MoveAdd, ChangeId{}, &renamed_content);
	renamed_add.MoveSource = "Other.txt";
	const DepotSubmitFile renamed_pair[] = {MakeSubmitFile("Other.txt", EFileAction::MoveDelete, ChangeId{1}, nullptr), renamed_add};
	REQUIRE((RunSubmit(depot, MakePlan(fixture.Workspace, fixture.Admin, renamed_pair, "Edit and move")) == ChangeId{3}));
	CHECK(DescribeState(depot, fixture.Main, {}) == "Dst/A.txt@2 Renamed.txt@3");
	CHECK(depot.ResolveRevision(fixture.Main, "Renamed.txt", RevisionHead{})->Content == renamed_content.Id);

	const DepotAddFile fresh{"Fresh.txt", FileType::Default(EFileTypeBase::Text)};
	REQUIRE(depot.OpenForAdd(fixture.Workspace, fixture.Admin, Span<const DepotAddFile>(&fresh, 1)).has_value());
	const DepotMoveFile add_move{"Fresh.txt", "New/Fresh.txt", ChangeId{}, FileType(), false};
	DepotResult<Array<DepotMovedFile>> add_moved = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&add_move, 1));
	REQUIRE(add_moved.has_value());
	CHECK_FALSE((*add_moved)[0].bSourceOpened);
	CHECK((*add_moved)[0].Target.Action == EFileAction::Add);
	CHECK((*add_moved)[0].Target.Path == "New/Fresh.txt");
	CHECK(FindOpened(depot, fixture.Workspace, "Fresh.txt").Path.IsEmpty());
	CHECK(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&add_move, 1)).has_value());
	CHECK(CountRows(depot, "Opened") == 1);
}

TEST_CASE("Depot: a move of a file another workspace locked is refused alone")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUpTwo().has_value());
	Depot& depot = fixture.Store;
	REQUIRE((AddTyped(depot, fixture.Workspace, fixture.Admin, {"Art.psd", "Free.psd"}, FileType::Default(EFileTypeBase::Binary)) == ChangeId{1}));
	REQUIRE(OpenExisting(depot, fixture.BobWorkspace, fixture.Bob, EFileAction::Edit, {"Art.psd"}, ChangeId{1}).has_value());

	Array<DepotMoveFile> moves;
	moves.PushBack(DepotMoveFile{"Art.psd", "Old/Art.psd", ChangeId{1}, FileType(), false});
	moves.PushBack(DepotMoveFile{"Free.psd", "Old/Free.psd", ChangeId{1}, FileType(), false});
	DepotResult<Array<DepotMovedFile>> moved = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, moves);
	REQUIRE(moved.has_value());
	REQUIRE(moved->Size() == 2);
	CHECK((*moved)[0].Target.Refusal == EErrorCode::LockedByOther);
	CHECK((*moved)[0].Target.LockWorkspaceName == "bob-pc");
	CHECK_FALSE((*moved)[0].bSourceOpened);
	CHECK_FALSE((*moved)[1].Target.IsRefused());
	CHECK((*moved)[1].Source.bLocked);
	CHECK((*moved)[1].Target.bLocked);
	CHECK(CountRows(depot, "Opened") == 3);
	CHECK(CountRows(depot, "Locks") == 2);
}

TEST_CASE("Depot: a rename in case only is one opened row and one MoveAdd revision of the same file")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	const String paths[] = {"Readme.md"};
	REQUIRE((AddAndSubmit(depot, fixture.Workspace, fixture.Admin, paths, "Add") == ChangeId{1}));

	const DepotMoveFile same{"Readme.md", "Readme.md", ChangeId{1}, FileType(), false};
	CHECK(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&same, 1)).error().Code() == EErrorCode::InvalidArgument);

	const DepotMoveFile rename{"Readme.md", "README.md", ChangeId{1}, FileType(), false};
	DepotResult<Array<DepotMovedFile>> moved = depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&rename, 1));
	REQUIRE(moved.has_value());
	REQUIRE(moved->Size() == 1);
	CHECK_FALSE((*moved)[0].bSourceOpened);
	const DepotOpenedFile& renamed = (*moved)[0].Target;
	CHECK(renamed.Path == "README.md");
	CHECK(renamed.Action == EFileAction::MoveAdd);
	CHECK(renamed.MoveSource == "Readme.md");
	CHECK(renamed.BaseChange == ChangeId{1});
	CHECK(renamed.HeadChange == ChangeId{1});
	CHECK(CountRows(depot, "Opened") == 1);
	CHECK(depot.MoveFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, Span<const DepotMoveFile>(&rename, 1))->Size() == 1);

	DepotSubmitFile file = MakeSubmitFile("README.md", EFileAction::MoveAdd, ChangeId{1}, nullptr);
	file.MoveSource = "Readme.md";
	DepotResult<ChangeId> change = SubmitOne(depot, fixture.Workspace, fixture.Admin, file);
	REQUIRE(change.has_value());
	CHECK(*change == ChangeId{2});
	CHECK(CountRows(depot, "Files") == 1);
	CHECK(CountRows(depot, "Files WHERE Path = 'README.md'") == 1);
	CHECK(CountRows(depot, "Revisions WHERE Change = 2") == 1);
	CHECK(CountRows(depot, "Revisions WHERE Change = 2 AND Action = 3 AND SourceFile = File AND Number = 2") == 1);
	CHECK(DescribeState(depot, fixture.Main, {}) == "README.md@2");
	CHECK(depot.ResolveRevision(fixture.Main, "readme.md", RevisionHead{})->Content == MakeTestContent("Readme.md", 1).Id);
	CHECK(depot.GetFileLog(fixture.Main, "readme.md", Depot::kAllRows)->Size() == 2);
}

TEST_CASE("Depot: numbered pending changes hold files, reopen them, submit and go when emptied")
{
	TwoUserFixture fixture;
	REQUIRE(fixture.SetUpTwo().has_value());
	Depot& depot = fixture.Store;

	const UUID key;
	DepotResult<DepotCreatedPendingChange> made = depot.CreatePendingChange(fixture.Workspace, fixture.Admin, "First", key);
	REQUIRE(made.has_value());
	CHECK(made->bCreated);
	const DepotPendingChange first = made->Change;
	CHECK(first.Id == PendingChangeId{1});
	CHECK(first.WorkspaceName == "admin-pc");
	CHECK(first.UserName == "admin");
	CHECK(Format("{}", first.Id) == "p1");
	DepotResult<DepotCreatedPendingChange> resent = depot.CreatePendingChange(fixture.Workspace, fixture.Admin, "First", key);
	REQUIRE(resent.has_value());
	CHECK_FALSE(resent->bCreated);
	CHECK(resent->Change.Id == first.Id);
	CHECK(depot.CreatePendingChange(fixture.BobWorkspace, fixture.Bob, "Stolen", key).error().Code() == EErrorCode::InvalidArgument);
	DepotResult<DepotCreatedPendingChange> made_second = depot.CreatePendingChange(fixture.Workspace, fixture.Admin, "");
	REQUIRE(made_second.has_value());
	const DepotPendingChange second = made_second->Change;
	CHECK(second.Id == PendingChangeId{2});
	CHECK(depot.CreatePendingChange(fixture.Workspace, fixture.Bob, "Not mine").error().Code() == EErrorCode::PermissionDenied);
	DepotResult<DepotPendingChange> renamed = depot.UpdatePendingChange(fixture.Workspace, fixture.Admin, second.Id, "Second");
	REQUIRE(renamed.has_value());
	CHECK(renamed->Description == "Second");
	CHECK(depot.UpdatePendingChange(fixture.Workspace, fixture.Admin, PendingChangeId{9}, "x").error().Code() == EErrorCode::NotFound);
	CHECK(depot.UpdatePendingChange(fixture.BobWorkspace, fixture.Bob, second.Id, "x").error().Code() == EErrorCode::PermissionDenied);

	Array<DepotOpenFile> adds;
	for (const char* path : {"A.txt", "B.txt"})
	{
		DepotOpenFile& add = adds.EmplaceBack();
		add.Path = path;
		add.Type = FileType::Default(EFileTypeBase::Text);
	}

	REQUIRE(depot.OpenFiles(fixture.Workspace, fixture.Admin, first.Id, EFileAction::Add, adds).has_value());
	CHECK(depot.OpenFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, EFileAction::Add, adds).error().Code() == EErrorCode::InvalidArgument);
	CHECK(depot.OpenFiles(fixture.BobWorkspace, fixture.Bob, first.Id, EFileAction::Add, adds).error().Code() == EErrorCode::PermissionDenied);
	CHECK(depot.OpenFiles(fixture.BobWorkspace, fixture.Bob, PendingChangeId{9}, EFileAction::Add, adds).error().Code() == EErrorCode::NotFound);
	CHECK(depot.DeletePendingChange(fixture.Workspace, fixture.Admin, first.Id).error().Code() == EErrorCode::InUse);
	CHECK(depot.DeletePendingChange(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange).error().Code() == EErrorCode::InvalidArgument);
	CHECK(depot.DeletePendingChange(fixture.BobWorkspace, fixture.Bob, first.Id).error().Code() == EErrorCode::PermissionDenied);

	const PathPattern a_path = Pattern("A.txt");
	const PathPattern nothing = Pattern("Nope.txt");
	CHECK(depot.ReopenFiles(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&nothing, 1), second.Id, {})->IsEmpty());
	CHECK(depot.ReopenFiles(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&a_path, 1), PendingChangeId{9}, {}).error().Code() == EErrorCode::NotFound);
	DepotResult<Array<DepotOpenedFile>> reopened = depot.ReopenFiles(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&a_path, 1), second.Id, FileType::Default(EFileTypeBase::Binary));
	REQUIRE(reopened.has_value());
	REQUIRE(reopened->Size() == 1);
	CHECK((*reopened)[0].Change == second.Id);
	CHECK((*reopened)[0].Type == FileType::Default(EFileTypeBase::Binary));
	CHECK_FALSE((*reopened)[0].bLocked);

	DepotResult<Array<DepotPendingChange>> listed = depot.ListPendingChanges(fixture.Workspace);
	REQUIRE(listed.has_value());
	REQUIRE(listed->Size() == 2);
	CHECK((*listed)[0].NumFiles == 1);
	CHECK((*listed)[1].NumFiles == 1);
	CHECK(depot.ListPendingChanges(fixture.BobWorkspace)->IsEmpty());
	CHECK(depot.ListPendingChanges({}, fixture.Main)->Size() == 2);
	CHECK(depot.ListPendingChanges({}, StreamId{9})->IsEmpty());

	REQUIRE(depot.ReopenFiles(fixture.Workspace, fixture.Admin, Span<const PathPattern>(&a_path, 1), first.Id, {}).has_value());
	Array<DepotSubmitFile> files;
	const String a_text[] = {"A.txt"};
	MakeAddFiles(a_text, 1, ChangeId{}, files);
	files[0].Type = FileType::Default(EFileTypeBase::Binary);
	DepotSubmitPlan plan = MakePlan(fixture.Workspace, fixture.Admin, files, "Only A");
	CHECK(depot.BeginSubmit(plan).error().Code() == EErrorCode::NotOpened);
	plan.Change = first.Id;
	REQUIRE((RunSubmit(depot, plan) == ChangeId{1}));
	CHECK(FindOpened(depot, fixture.Workspace, "B.txt").Change == first.Id);
	CHECK(depot.ListPendingChanges(fixture.Workspace)->Size() == 2);

	Array<DepotSubmitFile> rest;
	const String b_text[] = {"B.txt"};
	MakeAddFiles(b_text, 1, ChangeId{}, rest);
	DepotSubmitPlan rest_plan = MakePlan(fixture.Workspace, fixture.Admin, rest, "Then B");
	rest_plan.Change = first.Id;
	REQUIRE((RunSubmit(depot, rest_plan) == ChangeId{2}));
	DepotResult<Array<DepotPendingChange>> after = depot.ListPendingChanges(fixture.Workspace);
	REQUIRE(after.has_value());
	REQUIRE(after->Size() == 1);
	CHECK((*after)[0].Id == second.Id);
	CHECK((*after)[0].NumFiles == 0);

	CHECK(*depot.DeletePendingChange(fixture.Workspace, fixture.Admin, second.Id));
	CHECK_FALSE(*depot.DeletePendingChange(fixture.Workspace, fixture.Admin, second.Id));
	CHECK(depot.ListPendingChanges()->IsEmpty());
	DepotResult<DepotCreatedPendingChange> third = depot.CreatePendingChange(fixture.BobWorkspace, fixture.Bob, "Bob's");
	REQUIRE(third.has_value());
	CHECK(third->Change.Id == PendingChangeId{3});
}

TEST_CASE("Depot: the type map gives an added file its type, later rows winning, and Binary is exclusive by default")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	TypeMap type_map;
	REQUIRE(type_map.AddRow("//.../*.dat", "Binary").has_value());
	REQUIRE(type_map.AddRow("//Game/Main/Raw/*.dat", "Binary-Exclusive").has_value());
	REQUIRE(type_map.AddRow("//.../*.cdf", "Text+Executable").has_value());
	REQUIRE(depot.SetTypeMap(type_map).has_value());

	DepotResult<TypeMap> stored = depot.GetTypeMap();
	REQUIRE(stored.has_value());
	REQUIRE(stored->Rows().Size() == 3);
	CHECK(stored->Rows()[0].Pattern.View() == "//.../*.dat");
	CHECK(stored->Rows()[1].Pattern.View() == "//Game/Main/Raw/*.dat");
	CHECK(stored->Rows()[1].Type == *FileType::Parse("Binary-Exclusive"));
	CHECK(stored->Rows()[2].Type == *FileType::Parse("Text+Executable"));

	struct Case
	{
		const char* Path;
		const char* Guess;
		bool bFromUser;
		const char* Expected;
	};

	const Case cases[] = {
		{"Hero.dat", "Text", false, "Binary"},
		{"Raw/Big.dat", "Binary", false, "Binary-Exclusive"},
		{"Config.cdf", "Binary", false, "Text+Executable"},
		{"Notes.txt", "Text", false, "Text"},
		{"Image.png", "Binary-Exclusive", false, "Binary"},
		{"Icon.dat", "Binary-Exclusive", true, "Binary-Exclusive"},
	};

	Array<DepotOpenFile> files;

	for (const Case& entry : cases)
	{
		DepotOpenFile& file = files.EmplaceBack();
		file.Path = entry.Path;
		file.Type = *FileType::Parse(entry.Guess);
		file.bTypeFromUser = entry.bFromUser;
	}

	DepotResult<Array<DepotOpenedFile>> opened = depot.OpenFiles(fixture.Workspace, fixture.Admin, Depot::kDefaultPendingChange, EFileAction::Add, files);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Size() == std::size(cases));

	for (size_t index = 0; index < std::size(cases); ++index)
	{
		CHECK_MESSAGE((*opened)[index].Type == *FileType::Parse(cases[index].Expected), cases[index].Path);
	}

	REQUIRE(depot.SetTypeMap(TypeMap()).has_value());
	CHECK(depot.GetTypeMap()->Rows().IsEmpty());
}

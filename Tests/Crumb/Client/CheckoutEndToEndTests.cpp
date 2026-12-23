// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "ClientTestSupport.hpp"
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/FileLocks.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/ListOpened.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/ReconcileFiles.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>

using namespace CR;

namespace {

String LocalOf(TestWorkspace& workspace, StringView stream_path)
{
	return JoinPath(workspace.Local.GetRoot(), stream_path);
}

bool IsLocalReadOnly(TestWorkspace& workspace, StringView stream_path)
{
	const Result<bool> read_only = IsFileReadOnly(LocalOf(workspace, stream_path).View());

	return read_only.has_value() && *read_only;
}

String ReadLocal(TestWorkspace& workspace, StringView stream_path)
{
	const ByteBuffer bytes = ReadTestBytes(LocalOf(workspace, stream_path).View());

	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}


void SubmitNewFiles(TestWorkspace& workspace, std::initializer_list<const char*> paths)
{
	Array<String> list;

	for (const char* path : paths)
	{
		if (!FileExists(LocalOf(workspace, path).View()))
		{
			WriteTestText(LocalOf(workspace, path).View(), Format("first {}\n", path).View());
		}

		list.PushBack(String(path));
	}

	AddFilesOptions add;
	add.Paths = Span<const String>(list.Data(), list.Size());
	add.CurrentFolder = workspace.Local.GetRoot();
	ClientResult<AddFilesResult> added = AddFiles(workspace.Local, workspace.Session, add);
	REQUIRE(added.has_value());
	REQUIRE(added->Added.Size() == list.Size());
	SubmitOptions submit;
	submit.Description = "Files";
	ClientResult<SubmitChangeResult> submitted = SubmitChange(workspace.Local, workspace.Session, submit);

	if (!submitted)
	{
		FAIL(ToTestText(submitted.error().Message()));
	}
}

void SyncWorkspace(TestWorkspace& workspace)
{
	SyncOptions options;
	ClientResult<SyncFilesResult> synced = SyncFiles(workspace.Local, workspace.Session, nullptr, options);

	if (!synced)
	{
		FAIL(ToTestText(synced.error().Message()));
	}
}

ClientResult<CheckoutResult> Checkout(TestWorkspace& workspace, std::initializer_list<const char*> paths, bool sync_first = false, PendingChangeId change = kDefaultPendingChange)
{
	Array<String> list;

	for (const char* path : paths)
	{
		list.PushBack(String(path));
	}

	CheckoutOptions options;
	options.Paths = Span<const String>(list.Data(), list.Size());
	options.CurrentFolder = workspace.Local.GetRoot();
	options.bSyncFirst = sync_first;
	options.Change = change;

	return CheckoutFiles(workspace.Local, workspace.Session, options);
}

ClientResult<RevertFilesResult> Revert(TestWorkspace& workspace, std::initializer_list<const char*> paths, bool only_unchanged = false)
{
	Array<String> list;

	for (const char* path : paths)
	{
		list.PushBack(String(path));
	}

	RevertOptions options;
	options.Paths = Span<const String>(list.Data(), list.Size());
	options.CurrentFolder = workspace.Local.GetRoot();
	options.bOnlyUnchanged = only_unchanged;

	return RevertFiles(workspace.Local, workspace.Session, options);
}

Optional<OpenedRow> FindLocalOpened(TestWorkspace& workspace, StringView path)
{
	Result<Optional<OpenedRow>> found = workspace.Local.GetHaveList().FindOpened(path);
	REQUIRE(found.has_value());

	return *found;
}


Optional<WorkspaceFileStatus> StatusOf(const WorkspaceScan& scan, StringView path)
{
	for (const WorkspaceFileStatus& file : scan.Files)
	{
		if (file.StreamPath.View() == path)
		{
			return file;
		}
	}

	return {};
}


ReconcileEntry PlannedFor(const ReconcileResult& result, StringView path)
{
	for (const ReconcileEntry& entry : result.Planned)
	{
		if (entry.StreamPath.View() == path)
		{
			return entry;
		}
	}

	FAIL(ToTestText(Format("{} was not planned", path).View()));

	return {};
}


void MoveOnDisk(TestWorkspace& workspace, StringView from, StringView to)
{
	const String target = LocalOf(workspace, to);
	REQUIRE(CreateFolders(FolderOf(target.View())).has_value());
	REQUIRE(RenameFile(LocalOf(workspace, from).View(), target.View()).has_value());
}


void HijackFile(TestWorkspace& workspace, StringView path, StringView text)
{
	REQUIRE(SetFileReadOnly(LocalOf(workspace, path).View(), false).has_value());
	WriteTestText(LocalOf(workspace, path).View(), text);
}

} // namespace

TEST_CASE("Checkout makes a file writable and opened, and revert, revert -Unchanged, delete and move put files back")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "edits", server.Sub("Edits").View());
	SubmitNewFiles(workspace, {"Doc.txt", "Other.txt"});
	CHECK(IsLocalReadOnly(workspace, "Doc.txt"));

	ClientResult<CheckoutResult> checked = Checkout(workspace, {"Doc.txt"});
	REQUIRE(checked.has_value());
	REQUIRE(checked->Opened.Size() == 1);
	CHECK(checked->Opened[0].Action == EFileAction::Edit);
	CHECK(checked->Refused.IsEmpty());
	CHECK_FALSE(IsLocalReadOnly(workspace, "Doc.txt"));
	REQUIRE(FindLocalOpened(workspace, "Doc.txt").HasValue());

	StatusOptions status;
	ClientResult<WorkspaceScan> scan = GetStatus(workspace.Local, &workspace.Session, status);
	REQUIRE(scan.has_value());
	const Optional<WorkspaceFileStatus> opened = StatusOf(*scan, "Doc.txt");
	REQUIRE(opened.HasValue());
	CHECK(opened->State == EWorkspaceFileState::Opened);

	WriteTestText(LocalOf(workspace, "Doc.txt").View(), "changed\n");
	ClientResult<RevertFilesResult> reverted = Revert(workspace, {"Doc.txt"});
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Reverted.Size() == 1);
	CHECK(reverted->Reverted[0].bFetched);
	CHECK(ReadLocal(workspace, "Doc.txt") == "first Doc.txt\n");
	CHECK(IsLocalReadOnly(workspace, "Doc.txt"));
	CHECK_FALSE(FindLocalOpened(workspace, "Doc.txt").HasValue());

	REQUIRE(Checkout(workspace, {"Doc.txt", "Other.txt"}).has_value());
	WriteTestText(LocalOf(workspace, "Doc.txt").View(), "kept edit\n");
	ClientResult<RevertFilesResult> unchanged = Revert(workspace, {"..."}, true);
	REQUIRE(unchanged.has_value());
	REQUIRE(unchanged->Reverted.Size() == 1);
	CHECK(unchanged->Reverted[0].StreamPath == "Other.txt");
	CHECK_FALSE(unchanged->Reverted[0].bFetched);
	REQUIRE(unchanged->Skipped.Size() == 1);
	CHECK(unchanged->Skipped[0].Path == "Doc.txt");
	CHECK(IsLocalReadOnly(workspace, "Other.txt"));
	CHECK(ReadLocal(workspace, "Doc.txt") == "kept edit\n");
	CHECK(FindLocalOpened(workspace, "Doc.txt").HasValue());
	REQUIRE(Revert(workspace, {"Doc.txt"}).has_value());

	SUBCASE("Delete and revert")
	{
		const String paths[] = {String("Other.txt")};
		DeleteOptions options;
		options.Paths = Span<const String>(paths, 1);
		options.CurrentFolder = workspace.Local.GetRoot();
		ClientResult<OpeningResult> deleted = DeleteFiles(workspace.Local, workspace.Session, options);
		REQUIRE(deleted.has_value());
		REQUIRE(deleted->Opened.Size() == 1);
		CHECK(deleted->Opened[0].Action == EFileAction::Delete);
		CHECK_FALSE(FileExists(LocalOf(workspace, "Other.txt").View()));
		CHECK((*workspace.Local.GetHaveList().Find("Other.txt")).HasValue());

		ClientResult<RevertFilesResult> restored = Revert(workspace, {"Other.txt"});
		REQUIRE(restored.has_value());
		REQUIRE(restored->Reverted.Size() == 1);
		CHECK(ReadLocal(workspace, "Other.txt") == "first Other.txt\n");
		CHECK(IsLocalReadOnly(workspace, "Other.txt"));
	}

	SUBCASE("Move and revert, and a move of an edited file keeps the edit")
	{
		MoveOptions move;
		move.Source = "Doc.txt";
		move.Target = "Moved/Doc2.txt";
		move.CurrentFolder = workspace.Local.GetRoot();
		ClientResult<MoveResult> moved = MoveFiles(workspace.Local, workspace.Session, move);
		REQUIRE(moved.has_value());
		REQUIRE(moved->Moved.Size() == 1);
		CHECK(moved->Moved[0].Target.Action == EFileAction::MoveAdd);
		CHECK(moved->Moved[0].bSourceOpened);
		CHECK_FALSE(FileExists(LocalOf(workspace, "Doc.txt").View()));
		CHECK(ReadLocal(workspace, "Moved/Doc2.txt") == "first Doc.txt\n");
		CHECK_FALSE(IsLocalReadOnly(workspace, "Moved/Doc2.txt"));
		REQUIRE(FindLocalOpened(workspace, "Doc.txt").HasValue());
		CHECK(FindLocalOpened(workspace, "Doc.txt")->MoveTarget == "Moved/Doc2.txt");
		CHECK(FindLocalOpened(workspace, "Moved/Doc2.txt")->MoveSource == "Doc.txt");

		ClientResult<RevertFilesResult> undone = Revert(workspace, {"Moved/Doc2.txt"});
		REQUIRE(undone.has_value());
		CHECK(undone->Reverted.Size() == 2);
		CHECK(ReadLocal(workspace, "Doc.txt") == "first Doc.txt\n");
		CHECK(IsLocalReadOnly(workspace, "Doc.txt"));
		CHECK_FALSE(FileExists(LocalOf(workspace, "Moved/Doc2.txt").View()));
		CHECK_FALSE(FolderExists(LocalOf(workspace, "Moved").View()));
		CHECK(workspace.Local.GetHaveList().GetOpened()->IsEmpty());

		REQUIRE(Checkout(workspace, {"Doc.txt"}).has_value());
		WriteTestText(LocalOf(workspace, "Doc.txt").View(), "edited then moved\n");
		move.Target = "Doc3.txt";
		ClientResult<MoveResult> edited = MoveFiles(workspace.Local, workspace.Session, move);
		REQUIRE(edited.has_value());
		REQUIRE(edited->Moved.Size() == 1);
		CHECK(ReadLocal(workspace, "Doc3.txt") == "edited then moved\n");
		CHECK(FindLocalOpened(workspace, "Doc.txt")->Action == EFileAction::MoveDelete);
		CHECK(FindLocalOpened(workspace, "Doc3.txt")->Action == EFileAction::MoveAdd);
	}
}

TEST_CASE("Exclusive files: a second checkout is refused with the holder, -Sync catches up, and a forced unlock leaves a hijacked file")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	WriteTestBytes(LocalOf(first, "Hero.bin").View(), MakeNoiseBytes(4096, 9).ToByteView());
	SubmitNewFiles(first, {"Hero.bin"});
	SyncWorkspace(second);

	ClientResult<CheckoutResult> locked = Checkout(first, {"Hero.bin"});
	REQUIRE(locked.has_value());
	REQUIRE(locked->Opened.Size() == 1);
	CHECK(locked->Opened[0].bLocked);
	CHECK(FindLocalOpened(first, "Hero.bin")->bLocked);

	ClientResult<CheckoutResult> refused = Checkout(second, {"Hero.bin"});
	REQUIRE(refused.has_value());
	CHECK(refused->Opened.IsEmpty());
	REQUIRE(refused->Refused.Size() == 1);
	CHECK(refused->Refused[0].Refusal == EErrorCode::LockedByOther);
	CHECK(refused->Refused[0].LockWorkspaceName == "first");
	CHECK(refused->Refused[0].LockUserName == first.Session.GetUserName());
	CHECK(refused->Refused[0].LockTime != 0);
	CHECK(IsLocalReadOnly(second, "Hero.bin"));

	WriteTestBytes(LocalOf(first, "Hero.bin").View(), MakeNoiseBytes(4096, 10).ToByteView());
	SubmitOptions submit;
	submit.Description = "New hero";
	ClientResult<SubmitChangeResult> submitted = SubmitChange(first.Local, first.Session, submit);

	if (!submitted)
	{
		FAIL(ToTestText(submitted.error().Message()));
	}

	ClientResult<CheckoutResult> stale = Checkout(second, {"Hero.bin"});
	REQUIRE(stale.has_value());
	REQUIRE(stale->Refused.Size() == 1);
	CHECK(stale->Refused[0].Refusal == EErrorCode::OutOfDate);
	CHECK(stale->Refused[0].HeadChange == submitted->Change);

	ClientResult<CheckoutResult> caught_up = Checkout(second, {"Hero.bin"}, true);
	REQUIRE(caught_up.has_value());
	REQUIRE(caught_up->Synced.Size() == 1);
	REQUIRE(caught_up->Opened.Size() == 1);
	CHECK(caught_up->Opened[0].BaseChange == submitted->Change);
	CHECK(HaveSameBytes(ReadTestBytes(LocalOf(second, "Hero.bin").View()), MakeNoiseBytes(4096, 10)));
	CHECK_FALSE(IsLocalReadOnly(second, "Hero.bin"));

	WriteTestBytes(LocalOf(second, "Hero.bin").View(), MakeNoiseBytes(4000, 11).ToByteView());
	SyncWorkspace(first);
	const String patterns[] = {String("Hero.bin")};
	ClientResult<UnlockFilesResult> broken = UnlockFiles(first.Local, first.Session, Span<const String>(patterns, 1), first.Local.GetRoot(), true);
	REQUIRE(broken.has_value());
	REQUIRE(broken->Broken.Size() == 1);
	CHECK(broken->Broken[0].WorkspaceName == "second");
	CHECK(broken->Broken[0].Action == EFileAction::Edit);

	StatusOptions status;
	ClientResult<WorkspaceScan> scan = GetStatus(second.Local, &second.Session, status);
	REQUIRE(scan.has_value());
	const Optional<WorkspaceFileStatus> hijacked = StatusOf(*scan, "Hero.bin");
	REQUIRE(hijacked.HasValue());
	CHECK(hijacked->State == EWorkspaceFileState::Hijacked);
}

TEST_CASE("Pending changes are made, listed, edited and deleted, files move between them, and lock and unlock mark the opened copy")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "changes", server.Sub("Changes").View());
	SubmitNewFiles(workspace, {"Doc.txt"});

	ClientResult<PendingChangeRecord> created = CreatePendingChange(workspace.Session, "Work in progress");
	REQUIRE(created.has_value());
	CHECK(created->Change != kDefaultPendingChange);
	const PendingChangeId change = created->Change;

	REQUIRE(Checkout(workspace, {"Doc.txt"}, false, change).has_value());
	CHECK(FindLocalOpened(workspace, "Doc.txt")->PendingChange == change);

	ClientResult<Array<PendingChangeRecord>> listed = ListPendingChanges(workspace.Session);
	REQUIRE(listed.has_value());
	REQUIRE(listed->Size() == 1);
	CHECK((*listed)[0].OpenedCount == 1);
	CHECK((*listed)[0].Description == "Work in progress");

	ClientResult<PendingChangeRecord> updated = UpdatePendingChange(workspace.Session, change, "Better words");
	REQUIRE(updated.has_value());
	CHECK(updated->Description == "Better words");
	CHECK_FALSE(UpdatePendingChange(workspace.Session, kDefaultPendingChange, "x").has_value());

	ClientResult<bool> busy = DeletePendingChange(workspace.Session, change);
	REQUIRE_FALSE(busy.has_value());
	CHECK(HasErrorCode(busy.error(), EErrorCode::InUse));

	const String paths[] = {String("Doc.txt")};
	ClientResult<LockFilesResult> lock = LockFiles(workspace.Local, workspace.Session, Span<const String>(paths, 1), workspace.Local.GetRoot());
	REQUIRE(lock.has_value());
	REQUIRE(lock->Locked.Size() == 1);
	CHECK(lock->Locked[0].bLocked);
	CHECK(FindLocalOpened(workspace, "Doc.txt")->bLocked);

	ClientResult<UnlockFilesResult> unlock = UnlockFiles(workspace.Local, workspace.Session, Span<const String>(paths, 1), workspace.Local.GetRoot(), false);
	REQUIRE(unlock.has_value());
	REQUIRE(unlock->Unlocked.Size() == 1);
	CHECK_FALSE(FindLocalOpened(workspace, "Doc.txt")->bLocked);

	ReopenOptions reopen;
	reopen.Paths = Span<const String>(paths, 1);
	reopen.CurrentFolder = workspace.Local.GetRoot();
	reopen.Change = kDefaultPendingChange;
	ClientResult<OpeningResult> moved = ReopenFiles(workspace.Local, workspace.Session, reopen);
	REQUIRE(moved.has_value());
	REQUIRE(moved->Opened.Size() == 1);
	CHECK(moved->Opened[0].Change == kDefaultPendingChange);
	CHECK(FindLocalOpened(workspace, "Doc.txt")->PendingChange == kDefaultPendingChange);

	ListOpenedOptions list;
	ClientResult<Array<OpenedRecord>> opened = ListOpenedFiles(workspace.Local, workspace.Session, list);
	REQUIRE(opened.has_value());
	REQUIRE(opened->Size() == 1);
	CHECK((*opened)[0].WorkspaceName == "changes");

	ClientResult<bool> deleted = DeletePendingChange(workspace.Session, change);
	REQUIRE(deleted.has_value());
	CHECK(*deleted);
	CHECK(ListPendingChanges(workspace.Session)->IsEmpty());
}

TEST_CASE("Reconcile opens a hijacked edit, a missing file and an untracked file, and -Preview opens nothing")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "offline", server.Sub("Offline").View());
	SubmitNewFiles(workspace, {"Edit.txt", "Gone.txt", "Same.txt"});
	HijackFile(workspace, "Edit.txt", "worked on offline\n");
	REQUIRE(RemoveWorkspaceFile(workspace.Local, "Gone.txt").has_value());
	WriteTestText(LocalOf(workspace, "New.txt").View(), "brand new\n");

	ReconcileOptions preview;
	preview.bPreview = true;
	ClientResult<ReconcileResult> planned = ReconcileFiles(workspace.Local, workspace.Session, preview);
	REQUIRE(planned.has_value());
	CHECK(planned->bPreview);
	REQUIRE(planned->Planned.Size() == 3);
	CHECK(planned->Opened.IsEmpty());
	CHECK(workspace.Local.GetHaveList().GetOpened()->IsEmpty());

	ReconcileOptions options;
	ClientResult<ReconcileResult> reconciled = ReconcileFiles(workspace.Local, workspace.Session, options);
	REQUIRE(reconciled.has_value());
	REQUIRE(reconciled->Opened.Size() == 3);
	CHECK(reconciled->Refused.IsEmpty());
	CHECK(FindLocalOpened(workspace, "Edit.txt")->Action == EFileAction::Edit);
	CHECK(FindLocalOpened(workspace, "Gone.txt")->Action == EFileAction::Delete);
	CHECK(FindLocalOpened(workspace, "New.txt")->Action == EFileAction::Add);
	CHECK(ReadLocal(workspace, "Edit.txt") == "worked on offline\n");

	ListOpenedOptions list;
	ClientResult<Array<OpenedRecord>> opened = ListOpenedFiles(workspace.Local, workspace.Session, list);
	REQUIRE(opened.has_value());
	CHECK(opened->Size() == 3);
}

TEST_CASE("Reconcile opens a file moved outside Crumb as a move, and a moved and edited file or an ambiguous one as a delete and an add")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "moved", server.Sub("Moved").View());
	SubmitNewFiles(workspace, {"Sample/GameSettings.cdf", "Sample/Edited.txt", "Sample/Twin.txt"});
	MoveOnDisk(workspace, "Sample/GameSettings.cdf", "Sample/Misc/GameSettings.cdf");
	CHECK(IsLocalReadOnly(workspace, "Sample/Misc/GameSettings.cdf"));
	MoveOnDisk(workspace, "Sample/Edited.txt", "Sample/Misc/Edited.txt");
	HijackFile(workspace, "Sample/Misc/Edited.txt", "FIRST Sample/Edited.txt\n");
	const String twin = ReadLocal(workspace, "Sample/Twin.txt");
	REQUIRE(RemoveWorkspaceFile(workspace.Local, "Sample/Twin.txt").has_value());
	WriteTestText(LocalOf(workspace, "Copies/One.txt").View(), twin.View());
	WriteTestText(LocalOf(workspace, "Copies/Two.txt").View(), twin.View());

	StatusOptions status_options;
	ClientResult<WorkspaceScan> before = GetStatus(workspace.Local, &workspace.Session, status_options);
	REQUIRE(before.has_value());
	REQUIRE(StatusOf(*before, "Sample/GameSettings.cdf").HasValue());
	CHECK(StatusOf(*before, "Sample/GameSettings.cdf")->State == EWorkspaceFileState::Missing);
	CHECK(StatusOf(*before, "Sample/GameSettings.cdf")->MoveTarget == "Sample/Misc/GameSettings.cdf");
	REQUIRE(StatusOf(*before, "Sample/Misc/GameSettings.cdf").HasValue());
	CHECK(StatusOf(*before, "Sample/Misc/GameSettings.cdf")->State == EWorkspaceFileState::Untracked);
	CHECK(StatusOf(*before, "Sample/Misc/GameSettings.cdf")->MoveSource == "Sample/GameSettings.cdf");
	CHECK(StatusOf(*before, "Sample/Edited.txt")->MoveTarget.IsEmpty());
	CHECK(StatusOf(*before, "Copies/One.txt")->MoveSource.IsEmpty());

	ClientResult<WorkspaceScan> offline = GetStatus(workspace.Local, nullptr, status_options);
	REQUIRE(offline.has_value());
	CHECK(StatusOf(*offline, "Sample/Misc/GameSettings.cdf")->MoveSource == "Sample/GameSettings.cdf");

	status_options.bFindMoves = false;
	ClientResult<WorkspaceScan> unpaired = GetStatus(workspace.Local, nullptr, status_options);
	REQUIRE(unpaired.has_value());
	CHECK(StatusOf(*unpaired, "Sample/Misc/GameSettings.cdf")->MoveSource.IsEmpty());

	ReconcileOptions preview;
	preview.bPreview = true;
	ClientResult<ReconcileResult> planned = ReconcileFiles(workspace.Local, workspace.Session, preview);
	REQUIRE(planned.has_value());
	CHECK(planned->Planned.Size() == 7);
	CHECK(PlannedFor(*planned, "Sample/GameSettings.cdf").Action == EFileAction::MoveDelete);
	CHECK(PlannedFor(*planned, "Sample/GameSettings.cdf").MoveTarget == "Sample/Misc/GameSettings.cdf");
	CHECK(PlannedFor(*planned, "Sample/Misc/GameSettings.cdf").Action == EFileAction::MoveAdd);
	CHECK(PlannedFor(*planned, "Sample/Misc/GameSettings.cdf").MoveSource == "Sample/GameSettings.cdf");
	CHECK(workspace.Local.GetHaveList().GetOpened()->IsEmpty());

	ReconcileOptions options;
	ClientResult<ReconcileResult> reconciled = ReconcileFiles(workspace.Local, workspace.Session, options);
	REQUIRE(reconciled.has_value());
	CHECK(reconciled->Opened.Size() == 7);
	CHECK(reconciled->Refused.IsEmpty());
	REQUIRE(FindLocalOpened(workspace, "Sample/GameSettings.cdf").HasValue());
	CHECK(FindLocalOpened(workspace, "Sample/GameSettings.cdf")->Action == EFileAction::MoveDelete);
	CHECK(FindLocalOpened(workspace, "Sample/GameSettings.cdf")->MoveTarget == "Sample/Misc/GameSettings.cdf");
	REQUIRE(FindLocalOpened(workspace, "Sample/Misc/GameSettings.cdf").HasValue());
	CHECK(FindLocalOpened(workspace, "Sample/Misc/GameSettings.cdf")->Action == EFileAction::MoveAdd);
	CHECK(FindLocalOpened(workspace, "Sample/Misc/GameSettings.cdf")->MoveSource == "Sample/GameSettings.cdf");
	CHECK(ReadLocal(workspace, "Sample/Misc/GameSettings.cdf") == "first Sample/GameSettings.cdf\n");
	CHECK_FALSE(IsLocalReadOnly(workspace, "Sample/Misc/GameSettings.cdf"));
	CHECK_FALSE(FileExists(LocalOf(workspace, "Sample/GameSettings.cdf").View()));
	CHECK(FindLocalOpened(workspace, "Sample/Edited.txt")->Action == EFileAction::Delete);
	CHECK(FindLocalOpened(workspace, "Sample/Misc/Edited.txt")->Action == EFileAction::Add);
	CHECK(FindLocalOpened(workspace, "Sample/Twin.txt")->Action == EFileAction::Delete);
	CHECK(FindLocalOpened(workspace, "Copies/One.txt")->Action == EFileAction::Add);
	CHECK(FindLocalOpened(workspace, "Copies/Two.txt")->Action == EFileAction::Add);

	SubmitOptions submit;
	submit.Description = "Reconciled";
	ClientResult<SubmitChangeResult> submitted = SubmitChange(workspace.Local, workspace.Session, submit);

	if (!submitted)
	{
		FAIL(ToTestText(submitted.error().Message()));
	}

	ClientResult<ChangeDescription> described = DescribeChange(workspace.Session, submitted->Change);
	REQUIRE(described.has_value());
	bool found_move = false;

	for (const FileRecord& file : described->Files)
	{
		if (file.StreamPath == "Sample/Misc/GameSettings.cdf")
		{
			CHECK(file.Action == EFileAction::MoveAdd);
			found_move = true;
		}
	}

	CHECK(found_move);
	StatusOptions status;
	ClientResult<WorkspaceScan> scan = GetStatus(workspace.Local, &workspace.Session, status);
	REQUIRE(scan.has_value());
	CHECK(scan->Files.IsEmpty());
}

TEST_CASE("Move -Keep records a move already made on disk and leaves the files where they are")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "keep", server.Sub("Keep").View());
	SubmitNewFiles(workspace, {"Doc.txt"});
	MoveOnDisk(workspace, "Doc.txt", "Docs/Renamed.txt");
	HijackFile(workspace, "Docs/Renamed.txt", "edited after the move\n");
	REQUIRE(SetFileReadOnly(LocalOf(workspace, "Docs/Renamed.txt").View(), true).has_value());

	MoveOptions move;
	move.Source = "Doc.txt";
	move.Target = "Docs/Renamed.txt";
	move.CurrentFolder = workspace.Local.GetRoot();
	CHECK_FALSE(MoveFiles(workspace.Local, workspace.Session, move).has_value());

	move.bKeepLocal = true;
	ClientResult<MoveResult> moved = MoveFiles(workspace.Local, workspace.Session, move);
	REQUIRE(moved.has_value());
	REQUIRE(moved->Moved.Size() == 1);
	CHECK(moved->Moved[0].Target.Action == EFileAction::MoveAdd);
	CHECK(moved->Moved[0].bSourceOpened);
	CHECK(ReadLocal(workspace, "Docs/Renamed.txt") == "edited after the move\n");
	CHECK_FALSE(IsLocalReadOnly(workspace, "Docs/Renamed.txt"));
	CHECK_FALSE(FileExists(LocalOf(workspace, "Doc.txt").View()));
	CHECK(FindLocalOpened(workspace, "Doc.txt")->Action == EFileAction::MoveDelete);
	CHECK(FindLocalOpened(workspace, "Docs/Renamed.txt")->MoveSource == "Doc.txt");
}

TEST_CASE("Status with the server stopped still tells an opened file from a hijacked one")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "stopped", server.Sub("Stopped").View());
	SubmitNewFiles(workspace, {"Opened.txt", "Hijacked.txt"});
	REQUIRE(Checkout(workspace, {"Opened.txt"}).has_value());
	WriteTestText(LocalOf(workspace, "Opened.txt").View(), "checked out edit\n");
	HijackFile(workspace, "Hijacked.txt", "edited without checkout\n");
	server.Stop();

	StatusOptions status;
	ClientResult<WorkspaceScan> scan = GetStatus(workspace.Local, nullptr, status);
	REQUIRE(scan.has_value());
	const Optional<WorkspaceFileStatus> opened = StatusOf(*scan, "Opened.txt");
	const Optional<WorkspaceFileStatus> hijacked = StatusOf(*scan, "Hijacked.txt");
	REQUIRE(opened.HasValue());
	REQUIRE(hijacked.HasValue());
	CHECK(opened->State == EWorkspaceFileState::Opened);
	CHECK(opened->bDiffersFromBase);
	CHECK(hijacked->State == EWorkspaceFileState::Hijacked);
}

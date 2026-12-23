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
#include <Crumb/Client/DiffFiles.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/PrintFile.hpp>
#include <Crumb/Client/ResolveFiles.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Common/Content/Chunker.hpp>

using namespace CR;

namespace {

#define REQUIRE_OK(expr)                                \
	do                                                  \
	{                                                   \
		if (!(expr).has_value())                        \
		{                                               \
			FAIL(ToTestText((expr).error().Message())); \
		}                                               \
	} while (false)

String ReadTextFile(StringView path)
{
	ByteBuffer bytes = ReadTestBytes(path);

	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

void SyncToHead(TestWorkspace& ws)
{
	SyncOptions opts;
	ClientResult<SyncFilesResult> synced = SyncFiles(ws.Local, ws.Session, nullptr, opts);
	REQUIRE_OK(synced);
}

ChangeId AddAndSubmit(TestWorkspace& ws, Span<const String> paths, StringView description)
{
	AddFilesOptions add_opts;
	add_opts.Paths = paths;
	ClientResult<AddFilesResult> added = AddFiles(ws.Local, ws.Session, add_opts);
	REQUIRE_OK(added);

	SubmitOptions sub_opts;
	sub_opts.Description = description;
	ClientResult<SubmitChangeResult> submitted = SubmitChange(ws.Local, ws.Session, sub_opts);
	REQUIRE_OK(submitted);

	return submitted->Change;
}

void CheckoutOne(TestWorkspace& ws, StringView path, PendingChangeId change = kDefaultPendingChange)
{
	const String one[] = {String(path)};
	CheckoutOptions opts;
	opts.Paths = Span<const String>(one, 1);
	opts.Change = change;
	ClientResult<CheckoutResult> checked = CheckoutFiles(ws.Local, ws.Session, opts);
	REQUIRE_OK(checked);
	REQUIRE(checked->Opened.Size() == 1);
	REQUIRE(checked->Refused.IsEmpty());
}

} // namespace

TEST_CASE("Shelving: shelve from default promotes pending change, supports print/diff @pN, unshelve in another workspace, submit and delete")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Source/Main.txt").View(), "line1\nline2\nline3\n");
	const String init_paths[] = {String("Source/Main.txt")};
	const ChangeId c1 = AddAndSubmit(ws1, init_paths, "Initial commit");
	REQUIRE(c1 == ChangeId(1));

	SyncToHead(ws2);

	// Edit in ws1 (default pending change) and shelve.
	CheckoutOne(ws1, "Source/Main.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Source/Main.txt").View(), "line1\nshelved-line2\nline3\n");

	ShelveOptions shelve_opts;
	shelve_opts.Description = "Shelved text edit";
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, shelve_opts);
	REQUIRE_OK(shelved);
	CHECK(shelved->bCreatedPendingChange);
	CHECK(shelved->Change != kDefaultPendingChange);
	CHECK(shelved->Files.Size() == 1);
	CHECK(shelved->TotalShelfFiles == 1);

	const PendingChangeId shelf_id = shelved->Change;

	// ListShelves & DescribeShelf from ws2.
	ClientResult<Array<ShelfRecord>> listed = ListShelves(ws2.Session);
	REQUIRE(listed.has_value());
	REQUIRE(listed->Size() == 1);
	CHECK((*listed)[0].Change == shelf_id);
	CHECK((*listed)[0].FileCount == 1);
	CHECK((*listed)[0].Stream.View() == kTestStream);
	CHECK((*listed)[0].Description == "Shelved text edit");

	ListShelvesOptions user_filter;
	user_filter.UserName = "nonexistent";
	ClientResult<Array<ShelfRecord>> empty_list = ListShelves(ws2.Session, user_filter);
	REQUIRE(empty_list.has_value());
	CHECK(empty_list->IsEmpty());

	ClientResult<ShelfDescription> described = DescribeShelf(ws2.Session, shelf_id);
	REQUIRE(described.has_value());
	REQUIRE(described->Files.Size() == 1);
	CHECK(described->Files[0].StreamPath == "Source/Main.txt");
	CHECK(described->Files[0].BaseChange == c1);

	// Print File@pN from ws2.
	String printed_text;
	const String shelf_spec = Format("Source/Main.txt@{}", shelf_id);
	ClientResult<PrintedFile> printed = PrintFile(
		&ws2.Local,
		ws2.Session,
		shelf_spec.View(),
		StringView(),
		nullptr,
		[&](ConstByteView bytes) -> Result<> {
			printed_text.Append(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));

			return {};
		});
	REQUIRE_OK(printed);
	CHECK(printed_text == "line1\nshelved-line2\nline3\n");

	// Diff File@1 against @pN in ws2.
	String diff_text;
	const String diff_paths[] = {String("Source/Main.txt@1")};
	DiffOptions diff_opts;
	diff_opts.Paths = Span<const String>(diff_paths, 1);
	const String against_shelf = Format("@{}", shelf_id);
	diff_opts.Against = against_shelf.View();
	ClientResult<DiffFilesResult> diffed = DiffFiles(ws2.Local, ws2.Session, diff_opts, [&](StringView text) -> Result<> {
		diff_text.Append(text);

		return {};
	});
	REQUIRE_OK(diffed);
	REQUIRE(diffed->Files.Size() == 1);
	CHECK(diffed->Files[0].bDiffers);
	CHECK(diff_text.View().Contains("-line2"));
	CHECK(diff_text.View().Contains("+shelved-line2"));
	CHECK(diff_text.View().Contains(Format("@{}", shelf_id).View()));

	// Unshelve row 1: workspace has the shelf's base, not opened -> ready to work on, writable.
	UnshelveOptions unshelve_opts;
	unshelve_opts.ShelfChange = shelf_id;
	ClientResult<UnshelveResult> unshelved = UnshelveFiles(ws2.Local, ws2.Session, unshelve_opts);
	REQUIRE_OK(unshelved);
	REQUIRE(unshelved->Files.Size() == 1);
	CHECK(unshelved->Files[0].Outcome == EUnshelveOutcome::Opened);
	CHECK(!unshelved->Files[0].Opened.bNeedsResolve);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Source/Main.txt").View()) == "line1\nshelved-line2\nline3\n");

	const Result<bool> ro = IsFileReadOnly(JoinPath(ws2.Local.GetRoot(), "Source/Main.txt").View());
	REQUIRE(ro.has_value());
	CHECK(!*ro);

	// Shelf stays after unshelve.
	CHECK(DescribeShelf(ws2.Session, shelf_id).has_value());

	// Submit from ws2.
	SubmitOptions sub_ws2;
	sub_ws2.Description = "Submitted from ws2 after unshelve";
	ClientResult<SubmitChangeResult> sub2 = SubmitChange(ws2.Local, ws2.Session, sub_ws2);
	REQUIRE_OK(sub2);
	CHECK(sub2->Change == ChangeId(2));

	// Delete the shelf (from ws1, its owner).
	ClientResult<DeleteShelfResult> deleted = DeleteShelf(ws1.Session, shelf_id);
	REQUIRE(deleted.has_value());
	CHECK(deleted->bDeleted);
	CHECK(deleted->FilesRemoved == 1);
	CHECK(deleted->FilesRemaining == 0);
	CHECK(!DescribeShelf(ws2.Session, shelf_id).has_value());

	// Idempotent resend of DeleteShelf.
	ClientResult<DeleteShelfResult> deleted_again = DeleteShelf(ws1.Session, shelf_id);
	REQUIRE(deleted_again.has_value());
	CHECK(!deleted_again->bDeleted);
}

TEST_CASE("Shelving: unshelve table row 2 (newer revision, not opened, Text) schedules resolve and merges")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Doc.txt").View(), "top\nmid1\nmid2\nmid3\nbottom\n");
	const String init_paths[] = {String("Doc.txt")};
	AddAndSubmit(ws1, init_paths, "Initial Doc");
	SyncToHead(ws2);

	// ws1 edits top and shelves.
	CheckoutOne(ws1, "Doc.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Doc.txt").View(), "top-from-shelf\nmid1\nmid2\nmid3\nbottom\n");
	ShelveOptions shelve_opts;
	shelve_opts.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, shelve_opts);
	REQUIRE(shelved.has_value());
	const PendingChangeId shelf_id = shelved->Change;

	// ws2 edits bottom and submits change 2.
	CheckoutOne(ws2, "Doc.txt");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Doc.txt").View(), "top\nmid1\nmid2\nmid3\nbottom-from-c2\n");
	SubmitOptions sub_opts;
	sub_opts.Description = "Edit bottom";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub_opts).has_value());

	// ws2 now has change 2 (newer than shelf base 1), not opened, Text -> OpenedNeedsResolve.
	UnshelveOptions unshelve_opts;
	unshelve_opts.ShelfChange = shelf_id;
	ClientResult<UnshelveResult> unshelved = UnshelveFiles(ws2.Local, ws2.Session, unshelve_opts);
	REQUIRE_OK(unshelved);
	REQUIRE(unshelved->Files.Size() == 1);
	CHECK(unshelved->Files[0].Outcome == EUnshelveOutcome::OpenedNeedsResolve);
	CHECK(unshelved->Files[0].Opened.bNeedsResolve);
	CHECK(unshelved->Files[0].Opened.BaseChange == ChangeId(1));
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Doc.txt").View()) == "top-from-shelf\nmid1\nmid2\nmid3\nbottom\n");

	// Resolve auto merges shelf (yours) with change 2 (theirs) against base 1!
	ResolveOptions resolve_opts;
	resolve_opts.Mode = EResolveMode::Auto;
	ClientResult<ResolveFilesResult> resolved = ResolveFiles(ws2.Local, ws2.Session, resolve_opts);
	REQUIRE_OK(resolved);
	REQUIRE(resolved->Files.Size() == 1);
	CHECK(resolved->Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Doc.txt").View()) == "top-from-shelf\nmid1\nmid2\nmid3\nbottom-from-c2\n");

	SubmitOptions sub_merged;
	sub_merged.Description = "Submit resolved shelf";
	ClientResult<SubmitChangeResult> sub3 = SubmitChange(ws2.Local, ws2.Session, sub_merged);
	REQUIRE_OK(sub3);
	CHECK(sub3->Change == ChangeId(3));
}

TEST_CASE("Shelving: unshelve table row 3 (newer revision, not opened, Exclusive) refuses naming changes and -Force overrides")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	const ByteBuffer v1 = MakeNoiseBytes(256, 1);
	const ByteBuffer v_shelf = MakeNoiseBytes(256, 2);
	const ByteBuffer v2 = MakeNoiseBytes(256, 3);
	const ByteBuffer v3 = MakeNoiseBytes(256, 4);

	WriteTestBytes(JoinPath(ws1.Local.GetRoot(), "Art/Hero.bin").View(), v1.ToByteView());
	const String init_paths[] = {String("Art/Hero.bin")};
	AddAndSubmit(ws1, init_paths, "Initial Hero.bin");
	SyncToHead(ws2);

	// ws1 checks out Exclusive Binary, edits, and shelves with -Revert (releasing lock!).
	CheckoutOne(ws1, "Art/Hero.bin");
	WriteTestBytes(JoinPath(ws1.Local.GetRoot(), "Art/Hero.bin").View(), v_shelf.ToByteView());
	ShelveOptions shelve_opts;
	shelve_opts.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, shelve_opts);
	REQUIRE(shelved.has_value());
	const PendingChangeId shelf_id = shelved->Change;

	// ws2 submits two newer revisions (changes 2 and 3).
	CheckoutOne(ws2, "Art/Hero.bin");
	WriteTestBytes(JoinPath(ws2.Local.GetRoot(), "Art/Hero.bin").View(), v2.ToByteView());
	SubmitOptions sub2;
	sub2.Description = "Hero v2";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub2).has_value());

	CheckoutOne(ws2, "Art/Hero.bin");
	WriteTestBytes(JoinPath(ws2.Local.GetRoot(), "Art/Hero.bin").View(), v3.ToByteView());
	SubmitOptions sub3;
	sub3.Description = "Hero v3";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub3).has_value());

	// Unshelve without -Force -> Refused, naming changes 2 and 3 in between!
	UnshelveOptions unshelve_no_force;
	unshelve_no_force.ShelfChange = shelf_id;
	ClientResult<UnshelveResult> refused = UnshelveFiles(ws2.Local, ws2.Session, unshelve_no_force);
	REQUIRE(refused.has_value());
	REQUIRE(refused->Files.Size() == 1);
	CHECK(refused->Files[0].Outcome == EUnshelveOutcome::Refused);
	CHECK(refused->Files[0].Opened.Refusal == EErrorCode::OutOfDate);
	REQUIRE(refused->Files[0].ChangesBetween.Size() == 2);
	CHECK(refused->Files[0].ChangesBetween[0] == ChangeId(2));
	CHECK(refused->Files[0].ChangesBetween[1] == ChangeId(3));

	// Unshelve with -Force -> opens with base = change 3, takes lock, writes shelved content, submits!
	UnshelveOptions unshelve_force;
	unshelve_force.ShelfChange = shelf_id;
	unshelve_force.bForce = true;
	ClientResult<UnshelveResult> forced = UnshelveFiles(ws2.Local, ws2.Session, unshelve_force);
	REQUIRE_OK(forced);
	REQUIRE(forced->Files.Size() == 1);
	CHECK(forced->Files[0].Outcome == EUnshelveOutcome::Opened);
	CHECK(forced->Files[0].Opened.BaseChange == ChangeId(3));
	CHECK(forced->Files[0].Opened.bLocked);
	CHECK(HaveSameBytes(ReadTestBytes(JoinPath(ws2.Local.GetRoot(), "Art/Hero.bin").View()), v_shelf));

	SubmitOptions sub4;
	sub4.Description = "Force-unshelved Hero";
	ClientResult<SubmitChangeResult> committed = SubmitChange(ws2.Local, ws2.Session, sub4);
	REQUIRE_OK(committed);
	CHECK(committed->Change == ChangeId(4));
}

TEST_CASE("Shelving: unshelve table row 4 (already opened) refuses without -Force, schedules resolve for Text and replaces Binary with -Force")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	const ByteBuffer bin_v1 = MakeNoiseBytes(128, 10);
	const ByteBuffer bin_shelf = MakeNoiseBytes(128, 20);
	const ByteBuffer bin_local = MakeNoiseBytes(128, 30);

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Notes.txt").View(), "a\nb\nc\nd\ne\n");
	WriteTestBytes(JoinPath(ws1.Local.GetRoot(), "Data.bin").View(), bin_v1.ToByteView());
	const String init_paths[] = {String("Notes.txt"), String("Data.bin")};
	AddAndSubmit(ws1, init_paths, "Initial Text + Binary");
	SyncToHead(ws2);

	// ws1 edits both and shelves with -Revert (so ws2 can also check out Binary).
	CheckoutOne(ws1, "Notes.txt");
	CheckoutOne(ws1, "Data.bin");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Notes.txt").View(), "a-shelf\nb\nc\nd\ne\n");
	WriteTestBytes(JoinPath(ws1.Local.GetRoot(), "Data.bin").View(), bin_shelf.ToByteView());
	ShelveOptions shelve_opts;
	shelve_opts.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, shelve_opts);
	REQUIRE(shelved.has_value());
	const PendingChangeId shelf_id = shelved->Change;

	// ws2 opens BOTH locally and makes its own edits.
	CheckoutOne(ws2, "Notes.txt");
	CheckoutOne(ws2, "Data.bin");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Notes.txt").View(), "a\nb\nc\nd\ne-local\n");
	WriteTestBytes(JoinPath(ws2.Local.GetRoot(), "Data.bin").View(), bin_local.ToByteView());

	// Without -Force -> both refused!
	UnshelveOptions no_force;
	no_force.ShelfChange = shelf_id;
	ClientResult<UnshelveResult> refused = UnshelveFiles(ws2.Local, ws2.Session, no_force);
	REQUIRE(refused.has_value());
	REQUIRE(refused->Files.Size() == 2);
	CHECK(refused->Files[0].Outcome == EUnshelveOutcome::Refused);
	CHECK(refused->Files[1].Outcome == EUnshelveOutcome::Refused);

	// With -Force -> Binary replaced on disk, Text scheduled for shelf resolve keeping local edits!
	UnshelveOptions force_opts;
	force_opts.ShelfChange = shelf_id;
	force_opts.bForce = true;
	ClientResult<UnshelveResult> forced = UnshelveFiles(ws2.Local, ws2.Session, force_opts);
	REQUIRE_OK(forced);
	REQUIRE(forced->Files.Size() == 2);

	bool saw_text_resolve = false;
	bool saw_bin_replace = false;

	for (const UnshelveFileResult& item : forced->Files)
	{
		if (item.Opened.StreamPath == "Notes.txt")
		{
			CHECK(item.Outcome == EUnshelveOutcome::ScheduleShelfResolve);
			CHECK(item.Opened.bNeedsResolve);
			saw_text_resolve = true;
		}
		else if (item.Opened.StreamPath == "Data.bin")
		{
			CHECK(item.Outcome == EUnshelveOutcome::ReplaceLocal);
			CHECK(!item.Opened.bNeedsResolve);
			saw_bin_replace = true;
		}
	}

	CHECK(saw_text_resolve);
	CHECK(saw_bin_replace);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Notes.txt").View()) == "a\nb\nc\nd\ne-local\n");
	CHECK(HaveSameBytes(ReadTestBytes(JoinPath(ws2.Local.GetRoot(), "Data.bin").View()), bin_shelf));

	// Resolve merges ws2's local edits with shelf's edits using shelf's base (change 1)!
	ResolveOptions resolve_opts;
	resolve_opts.Mode = EResolveMode::Auto;
	ClientResult<ResolveFilesResult> resolved = ResolveFiles(ws2.Local, ws2.Session, resolve_opts);
	REQUIRE_OK(resolved);
	REQUIRE(resolved->Files.Size() == 1);
	CHECK(resolved->Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Notes.txt").View()) == "a-shelf\nb\nc\nd\ne-local\n");

	// Submit succeeds with merged Text + replaced Binary.
	SubmitOptions sub;
	sub.Description = "Submit force-unshelved Text + Binary";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub).has_value());
}

TEST_CASE("Shelving: shelve -Revert cleans workspace, submit -Shelf publishes from server, and reshelve/submit deletes shelf")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "A.txt").View(), "a-v1\n");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Old.txt").View(), "old-v1\n");
	const String init_paths[] = {String("A.txt"), String("Old.txt")};
	AddAndSubmit(ws1, init_paths, "Init");
	SyncToHead(ws2);

	// Edit A.txt, Add New.txt, Move Old.txt -> Moved.txt, shelve with -Revert.
	CheckoutOne(ws1, "A.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "A.txt").View(), "a-shelved\n");

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "New.txt").View(), "brand-new\n");
	const String add_new[] = {String("New.txt")};
	AddFilesOptions add_opts;
	add_opts.Paths = Span<const String>(add_new, 1);
	REQUIRE(AddFiles(ws1.Local, ws1.Session, add_opts).has_value());

	MoveOptions move_opts;
	move_opts.Source = "Old.txt";
	move_opts.Target = "Moved.txt";
	REQUIRE(MoveFiles(ws1.Local, ws1.Session, move_opts).has_value());
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Moved.txt").View(), "moved-and-edited\n");

	ShelveOptions shelve_opts;
	shelve_opts.Description = "CI shelf";
	shelve_opts.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, shelve_opts);
	REQUIRE_OK(shelved);
	const PendingChangeId shelf_id = shelved->Change;

	// Workspace 1 is now clean (A.txt restored, Old.txt restored, Moved.txt & New.txt removed).
	CHECK(ReadTextFile(JoinPath(ws1.Local.GetRoot(), "A.txt").View()) == "a-v1\n");
	CHECK(ReadTextFile(JoinPath(ws1.Local.GetRoot(), "Old.txt").View()) == "old-v1\n");
	CHECK(!FileExists(JoinPath(ws1.Local.GetRoot(), "New.txt").View()));
	CHECK(!FileExists(JoinPath(ws1.Local.GetRoot(), "Moved.txt").View()));

	// Cannot delete pending change while it holds a shelf.
	ClientResult<bool> del_pc = DeletePendingChange(ws1.Session, shelf_id);
	REQUIRE(!del_pc.has_value());
	CHECK(del_pc.error().Code() == EErrorCode::InUse);

	// Submit the shelf straight from the server without any workspace bound!
	ClientResult<Connection> ci_conn = server.Connect();
	REQUIRE(ci_conn.has_value());
	SubmitShelfOptions submit_shelf_opts;
	submit_shelf_opts.Change = shelf_id;
	submit_shelf_opts.SubmitKey = UUID();
	ClientResult<SubmitShelfClientResult> published = SubmitShelf(*ci_conn, submit_shelf_opts);
	REQUIRE_OK(published);
	CHECK(published->Change == ChangeId(2));
	CHECK(!published->bAlreadyCommitted);
	CHECK(published->Files.Size() == 4);

	// Retry with same SubmitKey is idempotent.
	ClientResult<SubmitShelfClientResult> retry = SubmitShelf(*ci_conn, submit_shelf_opts);
	REQUIRE(retry.has_value());
	CHECK(retry->Change == ChangeId(2));
	CHECK(retry->bAlreadyCommitted);

	// Shelf is gone after SubmitShelf.
	CHECK(!DescribeShelf(*ci_conn, shelf_id).has_value());

	// Sync ws2 and verify every file from the shelf arrived!
	SyncToHead(ws2);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "A.txt").View()) == "a-shelved\n");
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "New.txt").View()) == "brand-new\n");
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Moved.txt").View()) == "moved-and-edited\n");
	CHECK(!FileExists(JoinPath(ws2.Local.GetRoot(), "Old.txt").View()));

	// Submitting a numbered pending change directly also deletes its shelf, and reshelving replaces named files.
	ClientResult<PendingChangeRecord> pc = CreatePendingChange(ws2.Session, "Reshelve test");
	REQUIRE(pc.has_value());
	CheckoutOne(ws2, "A.txt", pc->Change);
	CheckoutOne(ws2, "New.txt", pc->Change);
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "A.txt").View(), "a-reshelve-1\n");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "New.txt").View(), "new-reshelve-1\n");

	ShelveOptions s1;
	s1.Change = pc->Change;
	REQUIRE(ShelveFiles(ws2.Local, ws2.Session, s1).has_value());

	WriteTestText(JoinPath(ws2.Local.GetRoot(), "A.txt").View(), "a-reshelve-2\n");
	const String only_a[] = {String("A.txt")};
	ShelveOptions s2;
	s2.Change = pc->Change;
	s2.Paths = Span<const String>(only_a, 1);
	ClientResult<ShelveResult> reshelved = ShelveFiles(ws2.Local, ws2.Session, s2);
	REQUIRE(reshelved.has_value());
	CHECK(reshelved->TotalShelfFiles == 2);

	// Submit pc -> shelf automatically deleted!
	SubmitOptions sub_pc;
	sub_pc.Change = pc->Change;
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub_pc).has_value());
	CHECK(!DescribeShelf(ws2.Session, pc->Change).has_value());
}

TEST_CASE("Shelving exit test: large file differing from head by one chunk uploads exactly one chunk")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	// Build a multi-chunk file (~6 MiB of noise -> multiple chunks with 1 MiB average chunk size).
	ByteBuffer large = MakeNoiseBytes(6 * 1024 * 1024, 42);
	const String rel_path("Maps/BigLevel.pak");
	const String local_ws1 = JoinPath(ws1.Local.GetRoot(), rel_path.View());
	WriteTestBytes(local_ws1.View(), large.ToByteView());

	// Confirm how the server's chunker cuts it so we edit strictly inside one middle chunk without changing boundaries.
	const ChunkerSettings settings = ws1.Session.GetChunkerSettings();
	Chunker chunker(settings);
	REQUIRE(chunker.Update(large.ToByteView()).has_value());
	Result<ChunkedContent> orig_content = chunker.Finish();
	REQUIRE(orig_content.has_value());
	const Array<ContentChunk>& original_chunks = orig_content->Chunks;
	REQUIRE(original_chunks.Size() >= 3);

	const String init_paths[] = {rel_path};
	AddAndSubmit(ws1, init_paths, "Initial large map");
	SyncToHead(ws2);

	// Checkout and flip one byte inside the middle chunk's interior (far from cut window) so only 1 chunk changes.
	CheckoutOne(ws1, rel_path.View());
	const ContentChunk& target_chunk = original_chunks[original_chunks.Size() / 2];
	const size_t edit_offset = static_cast<size_t>(target_chunk.Offset + target_chunk.Size / 2);
	large.Data()[edit_offset] ^= std::byte(0xFF);

	// Verify locally that exactly 1 chunk changed hash.
	Chunker verify_chunker(settings);
	REQUIRE(verify_chunker.Update(large.ToByteView()).has_value());
	Result<ChunkedContent> new_content = verify_chunker.Finish();
	REQUIRE(new_content.has_value());
	REQUIRE(new_content->Chunks.Size() == original_chunks.Size());

	WriteTestBytes(local_ws1.View(), large.ToByteView());

	ShelveOptions shelve_opts;
	shelve_opts.Description = "One-chunk map edit";
	shelve_opts.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, shelve_opts);
	REQUIRE_OK(shelved);
	CHECK(shelved->Upload.ChunksSent == 1);
	CHECK(shelved->Upload.ChunksStored == 1);

	// Unshelve in ws2 and verify byte-for-byte identical.
	UnshelveOptions unshelve_opts;
	unshelve_opts.ShelfChange = shelved->Change;
	ClientResult<UnshelveResult> unshelved = UnshelveFiles(ws2.Local, ws2.Session, unshelve_opts);
	REQUIRE_OK(unshelved);
	REQUIRE(unshelved->Files.Size() == 1);
	CHECK(unshelved->Files[0].Outcome == EUnshelveOutcome::Opened);
	CHECK(HaveSameBytes(ReadTestBytes(JoinPath(ws2.Local.GetRoot(), rel_path.View()).View()), large));
}

TEST_CASE("Shelving: submit -Shelf refuses stale shelves and files locked by another workspace")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Text.txt").View(), "v1\n");
	WriteTestBytes(JoinPath(ws1.Local.GetRoot(), "Locked.bin").View(), MakeNoiseBytes(64, 7).ToByteView());
	const String init_paths[] = {String("Text.txt"), String("Locked.bin")};
	AddAndSubmit(ws1, init_paths, "Init");
	SyncToHead(ws2);

	// Shelf 1: edit Locked.bin, revert so ws2 can take the lock.
	CheckoutOne(ws1, "Locked.bin");
	WriteTestBytes(JoinPath(ws1.Local.GetRoot(), "Locked.bin").View(), MakeNoiseBytes(64, 8).ToByteView());
	ShelveOptions s1;
	s1.Description = "Locked shelf";
	s1.bRevert = true;
	ClientResult<ShelveResult> shelf1 = ShelveFiles(ws1.Local, ws1.Session, s1);
	REQUIRE_OK(shelf1);

	// ws2 takes exclusive lock on Locked.bin -> SubmitShelf refuses with LockedByOther.
	CheckoutOne(ws2, "Locked.bin");
	SubmitShelfOptions sub1;
	sub1.Change = shelf1->Change;
	ClientResult<SubmitShelfClientResult> locked_res = SubmitShelf(ws1.Session, sub1);
	REQUIRE(!locked_res.has_value());
	CHECK(locked_res.error().Code() == EErrorCode::LockedByOther);

	// Shelf 2: edit Text.txt, revert; ws2 submits newer revision -> SubmitShelf refuses with OutOfDate.
	CheckoutOne(ws1, "Text.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Text.txt").View(), "v-shelf\n");
	ShelveOptions s2;
	s2.Description = "Stale shelf";
	s2.bRevert = true;
	ClientResult<ShelveResult> shelf2 = ShelveFiles(ws1.Local, ws1.Session, s2);
	REQUIRE_OK(shelf2);

	CheckoutOne(ws2, "Text.txt");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Text.txt").View(), "v2\n");
	const String only_locked[] = {String("Locked.bin")};
	REQUIRE(RevertFiles(ws2.Local, ws2.Session, Span<const String>(only_locked, 1), StringView()).has_value());
	SubmitOptions sub_ws2;
	sub_ws2.Description = "Advance head";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub_ws2).has_value());

	SubmitShelfOptions sub2;
	sub2.Change = shelf2->Change;
	ClientResult<SubmitShelfClientResult> stale_res = SubmitShelf(ws1.Session, sub2);
	REQUIRE(!stale_res.has_value());
	CHECK(stale_res.error().Code() == EErrorCode::OutOfDate);
}

TEST_CASE("Shelving: unshelve -Force when shelf base is newer than workspace base merges cleanly and resolves")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Doc.txt").View(), "top\nmid1\nmid2\nmid3\nbottom\n");
	const String init_paths[] = {String("Doc.txt")};
	AddAndSubmit(ws1, init_paths, "Change 1");
	SyncToHead(ws2);

	// ws2 opens Doc.txt at base 1 and edits bottom.
	CheckoutOne(ws2, "Doc.txt");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Doc.txt").View(), "top\nmid1\nmid2\nmid3\nbottom-ws2\n");

	// ws1 edits mid2 and submits change 2, then edits top at base 2 and shelves.
	CheckoutOne(ws1, "Doc.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Doc.txt").View(), "top\nmid1\nmid2-c2\nmid3\nbottom\n");
	SubmitOptions sub2;
	sub2.Description = "Change 2";
	REQUIRE(SubmitChange(ws1.Local, ws1.Session, sub2).has_value());

	CheckoutOne(ws1, "Doc.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Doc.txt").View(), "top-shelf\nmid1\nmid2-c2\nmid3\nbottom\n");
	ShelveOptions sh;
	sh.Description = "Based on c2";
	sh.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, sh);
	REQUIRE_OK(shelved);

	// ws2 (still at base 1) force-unshelves the c2-based shelf and resolves!
	UnshelveOptions un;
	un.ShelfChange = shelved->Change;
	un.bForce = true;
	ClientResult<UnshelveResult> forced = UnshelveFiles(ws2.Local, ws2.Session, un);
	REQUIRE_OK(forced);
	REQUIRE(forced->Files.Size() == 1);
	CHECK(forced->Files[0].Outcome == EUnshelveOutcome::ScheduleShelfResolve);
	CHECK(forced->Files[0].Opened.BaseChange == ChangeId(1));
	CHECK(forced->Files[0].TargetBase == ChangeId(2));

	ResolveOptions res_opts;
	res_opts.Mode = EResolveMode::Auto;
	ClientResult<ResolveFilesResult> resolved = ResolveFiles(ws2.Local, ws2.Session, res_opts);
	REQUIRE_OK(resolved);
	REQUIRE(resolved->Files.Size() == 1);
	CHECK(resolved->Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Doc.txt").View()) == "top-shelf\nmid1\nmid2-c2\nmid3\nbottom-ws2\n");

	SubmitOptions sub3;
	sub3.Description = "Merged all three";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub3).has_value());
}

TEST_CASE("Shelving: unshelve -Force preserves pending sync resolve instead of dropping synced revision")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Sync.txt").View(), "l1\nl2\nl3\nl4\nl5\nl6\nl7\n");
	const String init_paths[] = {String("Sync.txt")};
	AddAndSubmit(ws1, init_paths, "Change 1");
	SyncToHead(ws2);

	// ws1 edits l1 at base 1 and shelves with -Revert.
	CheckoutOne(ws1, "Sync.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Sync.txt").View(), "l1-shelf\nl2\nl3\nl4\nl5\nl6\nl7\n");
	ShelveOptions sh;
	sh.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, sh);
	REQUIRE_OK(shelved);

	// ws2 opens at base 1 and edits l7.
	CheckoutOne(ws2, "Sync.txt");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Sync.txt").View(), "l1\nl2\nl3\nl4\nl5\nl6\nl7-ws2\n");

	// ws1 edits l4 and submits change 2; ws2 syncs (scheduling a sync resolve for change 2, NOT resolved yet).
	CheckoutOne(ws1, "Sync.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Sync.txt").View(), "l1\nl2\nl3\nl4-c2\nl5\nl6\nl7\n");
	SubmitOptions sub2;
	sub2.Description = "Change 2";
	REQUIRE(SubmitChange(ws1.Local, ws1.Session, sub2).has_value());
	SyncToHead(ws2);

	// ws2 force-unshelves the base-1 shelf. First resolve merges shelf, second resolve merges change 2!
	UnshelveOptions un;
	un.ShelfChange = shelved->Change;
	un.bForce = true;
	REQUIRE_OK(UnshelveFiles(ws2.Local, ws2.Session, un));

	ResolveOptions res_opts;
	res_opts.Mode = EResolveMode::Auto;
	ClientResult<ResolveFilesResult> res1 = ResolveFiles(ws2.Local, ws2.Session, res_opts);
	REQUIRE_OK(res1);
	REQUIRE(res1->Files.Size() == 1);
	CHECK(res1->Files[0].Outcome == EResolveOutcome::Resolved);

	ClientResult<ResolveFilesResult> res2 = ResolveFiles(ws2.Local, ws2.Session, res_opts);
	REQUIRE_OK(res2);
	REQUIRE(res2->Files.Size() == 1);
	CHECK(res2->Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Sync.txt").View()) == "l1-shelf\nl2\nl3\nl4-c2\nl5\nl6\nl7-ws2\n");

	SubmitOptions sub3;
	sub3.Description = "All edits preserved";
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub3).has_value());
}

TEST_CASE("Shelving: unshelve -Force on already-opened move pair and re-added Add file, plus move with pending shelf resolve")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Old.txt").View(), "a\nb\nc\nd\ne\n");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Readd.txt").View(), "old-content\n");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Movable.txt").View(), "x1\nx2\nx3\nx4\nx5\n");
	const String init_paths[] = {String("Old.txt"), String("Readd.txt"), String("Movable.txt")};
	AddAndSubmit(ws1, init_paths, "Init");

	// Delete Readd.txt in change 2 so re-adding it has BaseChange == 2 != 0.
	const String del_readd[] = {String("Readd.txt")};
	DeleteOptions del_opts;
	del_opts.Paths = Span<const String>(del_readd, 1);
	REQUIRE(DeleteFiles(ws1.Local, ws1.Session, del_opts).has_value());
	SubmitOptions sub_del;
	sub_del.Description = "Delete Readd.txt";
	REQUIRE(SubmitChange(ws1.Local, ws1.Session, sub_del).has_value());
	SyncToHead(ws2);

	// ws1 moves Old.txt -> New.txt (edits top), re-adds Readd.txt, edits Movable.txt top, and shelves with -Revert.
	MoveOptions mv;
	mv.Source = "Old.txt";
	mv.Target = "New.txt";
	REQUIRE(MoveFiles(ws1.Local, ws1.Session, mv).has_value());
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "New.txt").View(), "a-shelf\nb\nc\nd\ne\n");

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Readd.txt").View(), "readd-shelf\n");
	const String add_readd[] = {String("Readd.txt")};
	AddFilesOptions add_opts;
	add_opts.Paths = Span<const String>(add_readd, 1);
	REQUIRE(AddFiles(ws1.Local, ws1.Session, add_opts).has_value());

	CheckoutOne(ws1, "Movable.txt");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Movable.txt").View(), "x1-shelf\nx2\nx3\nx4\nx5\n");

	ShelveOptions sh;
	sh.bRevert = true;
	ClientResult<ShelveResult> shelved = ShelveFiles(ws1.Local, ws1.Session, sh);
	REQUIRE_OK(shelved);

	// ws2 makes the same move (editing bottom), re-adds Readd.txt, and edits Movable.txt bottom.
	REQUIRE(MoveFiles(ws2.Local, ws2.Session, mv).has_value());
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "New.txt").View(), "a\nb\nc\nd\ne-ws2\n");

	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Readd.txt").View(), "readd-local\n");
	REQUIRE(AddFiles(ws2.Local, ws2.Session, add_opts).has_value());

	CheckoutOne(ws2, "Movable.txt");
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Movable.txt").View(), "x1\nx2\nx3\nx4\nx5-ws2\n");

	// Force-unshelve into a numbered target change pN (-Into).
	ClientResult<PendingChangeRecord> into_pc = CreatePendingChange(ws2.Session, "Unshelved target");
	REQUIRE(into_pc.has_value());
	UnshelveOptions un;
	un.ShelfChange = shelved->Change;
	un.TargetChange = into_pc->Change;
	un.bForce = true;
	ClientResult<UnshelveResult> forced = UnshelveFiles(ws2.Local, ws2.Session, un);
	REQUIRE_OK(forced);

	// Move Movable.txt -> MovedAfter.txt while its shelf resolve is pending!
	MoveOptions mv_after;
	mv_after.Source = "Movable.txt";
	mv_after.Target = "MovedAfter.txt";
	mv_after.Change = into_pc->Change;
	REQUIRE(MoveFiles(ws2.Local, ws2.Session, mv_after).has_value());

	// Resolve New.txt and MovedAfter.txt with Auto (clean 3-way merges against base 1!), and Readd.txt with Theirs.
	const String auto_paths[] = {String("New.txt"), String("MovedAfter.txt")};
	ResolveOptions res_auto;
	res_auto.Paths = Span<const String>(auto_paths, 2);
	res_auto.Mode = EResolveMode::Auto;
	ClientResult<ResolveFilesResult> r_auto = ResolveFiles(ws2.Local, ws2.Session, res_auto);
	REQUIRE_OK(r_auto);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "New.txt").View()) == "a-shelf\nb\nc\nd\ne-ws2\n");
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "MovedAfter.txt").View()) == "x1-shelf\nx2\nx3\nx4\nx5-ws2\n");

	const String readd_only[] = {String("Readd.txt")};
	ResolveOptions res_theirs;
	res_theirs.Paths = Span<const String>(readd_only, 1);
	res_theirs.Mode = EResolveMode::Theirs;
	ClientResult<ResolveFilesResult> r_readd = ResolveFiles(ws2.Local, ws2.Session, res_theirs);
	REQUIRE_OK(r_readd);
	REQUIRE(r_readd->Files.Size() == 1);
	CHECK(r_readd->Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(ReadTextFile(JoinPath(ws2.Local.GetRoot(), "Readd.txt").View()) == "readd-shelf\n");

	SubmitOptions sub_into;
	sub_into.Change = into_pc->Change;
	REQUIRE(SubmitChange(ws2.Local, ws2.Session, sub_into).has_value());
}

TEST_CASE("Shelving: reshelving over a shelved move removes orphaned partner, and partial DeleteShelf removes move pairs")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws1 = CreateTestWorkspace(server, "ws1", server.Sub("ws1"));

	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Src.txt").View(), "v1\n");
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Keep.txt").View(), "keep-v1\n");
	const String init_paths[] = {String("Src.txt"), String("Keep.txt")};
	AddAndSubmit(ws1, init_paths, "Init");

	ClientResult<PendingChangeRecord> pc = CreatePendingChange(ws1.Session, "Original desc");
	REQUIRE(pc.has_value());

	MoveOptions mv;
	mv.Source = "Src.txt";
	mv.Target = "Dst.txt";
	mv.Change = pc->Change;
	REQUIRE(MoveFiles(ws1.Local, ws1.Session, mv).has_value());
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Dst.txt").View(), "moved\n");
	CheckoutOne(ws1, "Keep.txt", pc->Change);
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Keep.txt").View(), "keep-v2\n");

	ShelveOptions sh1;
	sh1.Change = pc->Change;
	ClientResult<ShelveResult> first = ShelveFiles(ws1.Local, ws1.Session, sh1);
	REQUIRE_OK(first);
	CHECK(first->TotalShelfFiles == 3);

	// Revert the move, edit Src.txt in the same pending change, and reshelve Src.txt only -> Dst.txt must be cleaned up!
	const String rev_src[] = {String("Src.txt")};
	RevertOptions rev_opts;
	rev_opts.Paths = Span<const String>(rev_src, 1);
	rev_opts.Change = pc->Change;
	REQUIRE(RevertFiles(ws1.Local, ws1.Session, rev_opts).has_value());

	CheckoutOne(ws1, "Src.txt", pc->Change);
	WriteTestText(JoinPath(ws1.Local.GetRoot(), "Src.txt").View(), "edited-instead\n");

	ShelveOptions sh2;
	sh2.Change = pc->Change;
	sh2.Paths = Span<const String>(rev_src, 1);
	ClientResult<ShelveResult> second = ShelveFiles(ws1.Local, ws1.Session, sh2);
	REQUIRE_OK(second);
	CHECK(second->TotalShelfFiles == 2);

	ClientResult<ShelfDescription> desc = DescribeShelf(ws1.Session, pc->Change);
	REQUIRE(desc.has_value());
	CHECK(desc->Files.Size() == 2);

	// SubmitShelf with description override succeeds cleanly (no orphaned MoveAdd!).
	SubmitShelfOptions sub_sh;
	sub_sh.Change = pc->Change;
	sub_sh.Description = "Overridden description";
	ClientResult<SubmitShelfClientResult> published = SubmitShelf(ws1.Session, sub_sh);
	REQUIRE_OK(published);
	CHECK(published->Files.Size() == 2);

	ClientResult<ChangeDescription> change_desc = DescribeChange(ws1.Session, published->Change);
	REQUIRE(change_desc.has_value());
	CHECK(change_desc->Change.Description == "Overridden description");

	// Partial DeleteShelf: shelf a move + another file in ws2, delete only MoveAdd path -> removes both halves of move!
	TestWorkspace ws2 = CreateTestWorkspace(server, "ws2", server.Sub("ws2"));
	SyncToHead(ws2);
	ClientResult<PendingChangeRecord> pc2 = CreatePendingChange(ws2.Session, "Partial delete");
	REQUIRE(pc2.has_value());
	MoveOptions mv2;
	mv2.Source = "Src.txt";
	mv2.Target = "Dst2.txt";
	mv2.Change = pc2->Change;
	REQUIRE_OK(MoveFiles(ws2.Local, ws2.Session, mv2));
	CheckoutOne(ws2, "Keep.txt", pc2->Change);
	WriteTestText(JoinPath(ws2.Local.GetRoot(), "Keep.txt").View(), "keep-v3\n");

	ShelveOptions sh3;
	sh3.Change = pc2->Change;
	sh3.bRevert = true;
	REQUIRE_OK(ShelveFiles(ws2.Local, ws2.Session, sh3));

	const String del_dst2[] = {String("Dst2.txt")};
	ClientResult<DeleteShelfResult> part_del = DeleteShelf(ws2.Session, pc2->Change, Span<const String>(del_dst2, 1));
	REQUIRE(part_del.has_value());
	CHECK(part_del->bDeleted);
	CHECK(part_del->FilesRemoved == 2);
	CHECK(part_del->FilesRemaining == 1);

	const String del_keep[] = {String("Keep.txt")};
	ClientResult<DeleteShelfResult> last_del = DeleteShelf(ws2.Session, pc2->Change, Span<const String>(del_keep, 1));
	REQUIRE(last_del.has_value());
	CHECK(last_del->bDeleted);
	CHECK(last_del->FilesRemoved == 1);
	CHECK(last_del->FilesRemaining == 0);
	CHECK(!DescribeShelf(ws2.Session, pc2->Change).has_value());
}

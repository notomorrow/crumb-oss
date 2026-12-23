// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/ManageWorkspaces.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Streams.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/VerifyWorkspace.hpp>

#include "ClientTestSupport.hpp"

using namespace CR;

namespace {

String ReadTestText(StringView path)
{
	const ByteBuffer bytes = ReadTestBytes(path);
	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

} // namespace

TEST_CASE("P4V parity: add to numbered CL, revert -Keep and -DeleteAdded, sync #none/#N/-Keep/-Force, verify")
{
	TestServer server;
	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws = CreateTestWorkspace(server, "parity-ws", server.Sub("ws"));
	const String root(ws.Local.GetRoot());

	// 1. Add directly to a numbered pending change
	const ClientResult<PendingChangeRecord> pending = CreatePendingChange(ws.Session, "Numbered add");
	REQUIRE(pending.has_value());

	WriteTestText(JoinPath(root.View(), "A.txt").View(), "v1\n");
	WriteTestText(JoinPath(root.View(), "Temp.txt").View(), "temp\n");

	const String add_paths[] = {String("A.txt"), String("Temp.txt")};
	AddFilesOptions add_opts;
	add_opts.Paths = Span<const String>(add_paths, 2);
	add_opts.CurrentFolder = root.View();
	add_opts.Change = pending->Change;
	const ClientResult<AddFilesResult> added = AddFiles(ws.Local, ws.Session, add_opts);
	REQUIRE(added.has_value());
	CHECK(added->Added.Size() == 2);

	// 2. Revert Temp.txt with -DeleteAdded removes it from disk too
	const String temp_path[] = {String("Temp.txt")};
	RevertOptions del_revert;
	del_revert.Paths = Span<const String>(temp_path, 1);
	del_revert.CurrentFolder = root.View();
	del_revert.bDeleteAdded = true;
	const ClientResult<RevertFilesResult> reverted_temp = RevertFiles(ws.Local, ws.Session, del_revert);
	REQUIRE(reverted_temp.has_value());
	CHECK(reverted_temp->Reverted.Size() == 1);
	CHECK_FALSE(FileExists(JoinPath(root.View(), "Temp.txt").View()));

	// Submit A.txt v1
	SubmitOptions submit1;
	submit1.Change = pending->Change;
	submit1.Description = "Add A.txt v1";
	const ClientResult<SubmitChangeResult> cl1 = SubmitChange(ws.Local, ws.Session, submit1);
	REQUIRE(cl1.has_value());

	// 3. Checkout, edit, revert -Keep preserves local edits on disk while closing opened state
	const String a_path[] = {String("A.txt")};
	CheckoutOptions co;
	co.Paths = Span<const String>(a_path, 1);
	co.CurrentFolder = root.View();
	REQUIRE(CheckoutFiles(ws.Local, ws.Session, co).has_value());
	WriteTestText(JoinPath(root.View(), "A.txt").View(), "v1 local kept\n");

	RevertOptions keep_revert;
	keep_revert.Paths = Span<const String>(a_path, 1);
	keep_revert.CurrentFolder = root.View();
	keep_revert.bKeepLocal = true;
	REQUIRE(RevertFiles(ws.Local, ws.Session, keep_revert).has_value());
	CHECK(ReadTestText(JoinPath(root.View(), "A.txt").View()).View() == "v1 local kept\n");

	// 4. Verify detects modified file on disk; sync -Force restores clean content
	const ClientResult<VerifyWorkspaceResult> dirty = VerifyWorkspace(ws.Local);
	REQUIRE(dirty.has_value());
	CHECK(dirty->Checked == 1);
	CHECK(dirty->Issues.Size() == 1);

	SyncOptions force_sync;
	force_sync.Paths = Span<const String>(a_path, 1);
	force_sync.CurrentFolder = root.View();
	force_sync.bForce = true;
	REQUIRE(SyncFiles(ws.Local, ws.Session, nullptr, force_sync).has_value());
	CHECK(ReadTestText(JoinPath(root.View(), "A.txt").View()).View() == "v1\n");

	const ClientResult<VerifyWorkspaceResult> clean = VerifyWorkspace(ws.Local);
	REQUIRE(clean.has_value());
	CHECK(clean->Issues.IsEmpty());

	// 5. Submit v2, then sync #1 (per-file revision #N), then sync -Keep (flush), then sync #none
	REQUIRE(CheckoutFiles(ws.Local, ws.Session, co).has_value());
	WriteTestText(JoinPath(root.View(), "A.txt").View(), "v1\nv2\n");
	SubmitOptions submit2;
	submit2.Description = "Edit A.txt v2";
	const ClientResult<SubmitChangeResult> cl2 = SubmitChange(ws.Local, ws.Session, submit2);
	REQUIRE(cl2.has_value());

	SyncOptions rev1_sync;
	rev1_sync.Paths = Span<const String>(a_path, 1);
	rev1_sync.CurrentFolder = root.View();
	rev1_sync.TargetRevision = 1;
	REQUIRE(SyncFiles(ws.Local, ws.Session, nullptr, rev1_sync).has_value());
	CHECK(ReadTestText(JoinPath(root.View(), "A.txt").View()).View() == "v1\n");

	SyncOptions flush_sync;
	flush_sync.Paths = Span<const String>(a_path, 1);
	flush_sync.CurrentFolder = root.View();
	flush_sync.bKeepLocal = true;
	REQUIRE(SyncFiles(ws.Local, ws.Session, nullptr, flush_sync).has_value());
	CHECK(ReadTestText(JoinPath(root.View(), "A.txt").View()).View() == "v1\n");
	const Result<Optional<HaveRow>> flushed_have = ws.Local.GetHaveList().Find("A.txt");
	REQUIRE(flushed_have.has_value());
	REQUIRE(flushed_have->HasValue());
	CHECK((*flushed_have)->Change == cl2->Change);

	SyncOptions none_sync;
	none_sync.Paths = Span<const String>(a_path, 1);
	none_sync.CurrentFolder = root.View();
	none_sync.bNone = true;
	none_sync.bForce = true;
	REQUIRE(SyncFiles(ws.Local, ws.Session, nullptr, none_sync).has_value());
	CHECK_FALSE(FileExists(JoinPath(root.View(), "A.txt").View()));

	// 6. UpdateWorkspace updates View and LineEndings on server and local config
	UpdateWorkspaceOptions upd;
	Array<String> new_view;
	new_view.PushBack(String("..."));
	new_view.PushBack(String("-Build/..."));
	upd.View = std::move(new_view);
	upd.LineEndings = ELineEndings::CRLF;
	const ClientResult<WorkspaceRecord> updated_ws = UpdateWorkspace(ws.Local, ws.Session, upd);
	REQUIRE(updated_ws.has_value());
	CHECK(updated_ws->Spec.View.Size() == 2);
	CHECK(ws.Local.GetConfig().LineEndings == ELineEndings::CRLF);
}

TEST_CASE("P4V parity: FileLog SourcePath, UpdateChangeDescription, Annotate, Undo, and Streams")
{
	TestServer server;
	if (!server.Start())
	{
		return;
	}

	TestWorkspace ws = CreateTestWorkspace(server, "stream-ws", server.Sub("ws2"));
	const String root(ws.Local.GetRoot());

	WriteTestText(JoinPath(root.View(), "Old.txt").View(), "first\nsecond\n");
	const String old_p[] = {String("Old.txt")};
	AddFilesOptions add_opts;
	add_opts.Paths = Span<const String>(old_p, 1);
	add_opts.CurrentFolder = root.View();
	REQUIRE(AddFiles(ws.Local, ws.Session, add_opts).has_value());

	SubmitOptions sub1;
	sub1.Description = "Initial commit";
	const ClientResult<SubmitChangeResult> cl1 = SubmitChange(ws.Local, ws.Session, sub1);
	REQUIRE(cl1.has_value());

	// Rename Old.txt -> New.txt and edit a line
	MoveOptions mv;
	mv.Source = "Old.txt";
	mv.Target = "New.txt";
	mv.CurrentFolder = root.View();
	REQUIRE(MoveFiles(ws.Local, ws.Session, mv).has_value());
	WriteTestText(JoinPath(root.View(), "New.txt").View(), "first\nsecond edited\nthird\n");
	SubmitOptions sub2;
	sub2.Description = "Rename and edit";
	const ClientResult<SubmitChangeResult> cl2 = SubmitChange(ws.Local, ws.Session, sub2);
	REQUIRE(cl2.has_value());

	// FileLog follows MoveAdd via authoritative SourcePath
	FileLogOptions fl;
	fl.StreamPath = "New.txt";
	const ClientResult<Array<FileLogEntry>> log = GetFileLog(ws.Local, ws.Session, fl);
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 2);
	CHECK((*log)[0].Revision.Change == cl2->Change);
	CHECK((*log)[0].Revision.SourcePath.View() == "//Game/Main/Old.txt");
	CHECK((*log)[1].Revision.Change == cl1->Change);

	// Edit submitted description
	const ClientResult<ChangeRecord> edited_cl = UpdateChangeDescription(ws.Session, cl2->Change, "Rename and edit (fixed)");
	REQUIRE(edited_cl.has_value());
	CHECK(edited_cl->Description.View() == "Rename and edit (fixed)");

	// Annotate follows blame across rename
	const ClientResult<AnnotateResult> annotated = AnnotateFile(ws.Local, ws.Session, "New.txt", root.View());
	REQUIRE(annotated.has_value());
	REQUIRE(annotated->Lines.Size() == 3);
	CHECK(annotated->Lines[0].Change == cl1->Change);
	CHECK(annotated->Lines[1].Change == cl2->Change);
	CHECK(annotated->Lines[2].Change == cl2->Change);

	// Streams: create //Game/Dev from //Game/Main, list, switch, edit, switch back, merge, close
	CreateStreamOptions create_stream;
	create_stream.Root = "//Game/Dev";
	create_stream.ParentRoot = "//Game/Main";
	create_stream.Description = "Branch Dev";
	const ClientResult<CreateStreamClientResult> dev = CreateStream(ws.Session, create_stream);
	REQUIRE(dev.has_value());
	CHECK(dev->Stream.Root.View() == "//Game/Dev");
	CHECK(dev->FileCount == 1);

	const ClientResult<Array<StreamRecord>> streams = ListStreams(ws.Session, "Game", false);
	REQUIRE(streams.has_value());
	CHECK(streams->Size() == 2);

	// Switch to //Game/Dev, add DevOnly.txt, submit
	REQUIRE(SwitchStream(ws.Local, ws.Session, "//Game/Dev").has_value());
	CHECK(ws.Local.GetConfig().Stream.View() == "//Game/Dev");
	WriteTestText(JoinPath(root.View(), "DevOnly.txt").View(), "from dev\n");
	const String dev_p[] = {String("DevOnly.txt")};
	AddFilesOptions dev_add;
	dev_add.Paths = Span<const String>(dev_p, 1);
	dev_add.CurrentFolder = root.View();
	REQUIRE(AddFiles(ws.Local, ws.Session, dev_add).has_value());
	SubmitOptions dev_sub;
	dev_sub.Description = "Add DevOnly on Dev";
	REQUIRE(SubmitChange(ws.Local, ws.Session, dev_sub).has_value());

	// Switch back to //Game/Main and merge //Game/Dev
	REQUIRE(SwitchStream(ws.Local, ws.Session, "//Game/Main").has_value());
	CHECK_FALSE(FileExists(JoinPath(root.View(), "DevOnly.txt").View()));

	StreamMergeOptions merge_preview;
	merge_preview.SourceStream = "//Game/Dev";
	merge_preview.bPreview = true;
	const ClientResult<StreamMergeResult> preview = MergeStream(ws.Local, ws.Session, merge_preview);
	REQUIRE(preview.has_value());
	CHECK(preview->Entries.Size() == 1);
	CHECK(preview->Entries[0].StreamPath.View() == "DevOnly.txt");

	StreamMergeOptions merge_run;
	merge_run.SourceStream = "//Game/Dev";
	const ClientResult<StreamMergeResult> merged = MergeStream(ws.Local, ws.Session, merge_run);
	REQUIRE(merged.has_value());
	CHECK(FileExists(JoinPath(root.View(), "DevOnly.txt").View()));

	// Close //Game/Dev
	const ClientResult<StreamRecord> closed = CloseStream(ws.Session, "//Game/Dev");
	REQUIRE(closed.has_value());
	CHECK(closed->bClosed);
}

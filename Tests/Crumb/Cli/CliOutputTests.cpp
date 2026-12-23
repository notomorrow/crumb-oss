// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Core/Json/JSON.hpp>
#include <Crumb/Cli/AddApplet.hpp>
#include <Crumb/Cli/CliOutput.hpp>
#include <Crumb/Cli/DescribeApplet.hpp>
#include <Crumb/Cli/LogApplet.hpp>
#include <Crumb/Cli/LoginApplet.hpp>
#include <Crumb/Cli/PrintApplet.hpp>
#include <Crumb/Cli/RevertApplet.hpp>
#include <Crumb/Cli/StatusApplet.hpp>
#include <Crumb/Cli/SubmitApplet.hpp>
#include <Crumb/Cli/SyncApplet.hpp>
#include <Crumb/Cli/WorkspaceApplet.hpp>

using namespace CR;
using namespace CR::Cli;

TEST_CASE("Every crumb command finds its applet by name")
{
	CHECK(FindApplet("login") == &GetAppletInfo<LoginApplet>());
	CHECK(FindApplet("workspace") == &GetAppletInfo<WorkspaceApplet>());
	CHECK(FindApplet("add") == &GetAppletInfo<AddApplet>());
	CHECK(FindApplet("revert") == &GetAppletInfo<RevertApplet>());
	CHECK(FindApplet("submit") == &GetAppletInfo<SubmitApplet>());
	CHECK(FindApplet("sync") == &GetAppletInfo<SyncApplet>());
	CHECK(FindApplet("status") == &GetAppletInfo<StatusApplet>());
	CHECK(FindApplet("log") == &GetAppletInfo<LogApplet>());
	CHECK(FindApplet("describe") == &GetAppletInfo<DescribeApplet>());
	CHECK(FindApplet("print") == &GetAppletInfo<PrintApplet>());
}

TEST_CASE("Output lines are a state, a path and an optional detail")
{
	CHECK(FormatOutputLine(OutputLine{String("add"), String("Source/Main.cpp"), String("Text")}).View() == "add Source/Main.cpp Text\n");
	CHECK(FormatOutputLine(OutputLine{String("untracked"), String("Notes.txt"), String()}).View() == "untracked Notes.txt\n");

	const String json = FormatOutputLineJson(OutputLine{String("opened"), String("A \"quoted\" name.txt"), String("for add")});
	CHECK(json.View().EndsWith("\n"));
	const Result<JSONValue> parsed = ParseJSON(json.View().Trimmed());
	REQUIRE(parsed.has_value());
	REQUIRE(parsed->IsObject());
	CHECK(parsed->AsObject().Find("state")->ToString().View() == "opened");
	CHECK(parsed->AsObject().Find("path")->ToString().View() == "A \"quoted\" name.txt");
	CHECK(parsed->AsObject().Find("detail")->ToString().View() == "for add");
}

TEST_CASE("Sizes and times print for people")
{
	CHECK(FormatByteSize(512).View() == "512 B");
	CHECK(FormatByteSize(100 * kKiB).View() == "100.0 KiB");
	CHECK(FormatByteSize(5 * kMiB).View() == "5.0 MiB");
	CHECK(FormatByteSize(3 * kGiB).View() == "3.00 GiB");
	CHECK(FormatUtcTime(0).View() == "1970-01-01 00:00:00");
	CHECK(FormatUtcTime(1'781'186'400).View() == "2026-06-11 14:00:00");
	CHECK(FirstLine("  first line \nsecond") == "first line");
}

TEST_CASE("Command results become one line per file")
{
	AddFilesResult added;
	added.Added.PushBack(AddedFile{String("A.txt"), FileType::Default(EFileTypeBase::Text)});
	added.Skipped.PushBack(SkippedFile{String("B@1.txt"), String("the depot refuses this name")});
	const Array<OutputLine> add_lines = DescribeAddResult(added);
	REQUIRE(add_lines.Size() == 2);
	CHECK(FormatOutputLine(add_lines[0]).View() == "add A.txt Text\n");
	CHECK(FormatOutputLine(add_lines[1]).View() == "skipped B@1.txt the depot refuses this name\n");

	SyncFilesResult synced;
	synced.Target = ChangeId(4);
	SyncFileAction& fetched = synced.Files.EmplaceBack();
	fetched.StreamPath = "A.txt";
	fetched.Action = ESyncAction::Add;
	FileRecord record;
	record.StreamPath = "A.txt";
	record.Change = ChangeId(3);
	fetched.Target = record;
	SyncFileAction& blocked = synced.Files.EmplaceBack();
	blocked.StreamPath = "B.txt";
	blocked.Action = ESyncAction::Blocked;
	blocked.Reason = "changed locally without checkout (hijacked)";
	const Array<OutputLine> sync_lines = DescribeSyncResult(synced);
	REQUIRE(sync_lines.Size() == 3);
	CHECK(FormatOutputLine(sync_lines[0]).View() == "added A.txt @3\n");
	CHECK(FormatOutputLine(sync_lines[1]).View() == "blocked B.txt changed locally without checkout (hijacked)\n");
	CHECK(sync_lines[2].State.View() == "synced");
	CHECK(sync_lines[2].Path.View() == "@4");

	WorkspaceScan scan;
	WorkspaceFileStatus& opened = scan.Files.EmplaceBack();
	opened.StreamPath = "A.txt";
	opened.State = EWorkspaceFileState::Opened;
	OpenedRow row;
	row.Action = EFileAction::Add;
	opened.Opened = row;
	WorkspaceFileStatus& bad = scan.Files.EmplaceBack();
	bad.StreamPath = "C#1.txt";
	bad.State = EWorkspaceFileState::Untracked;
	bad.bBadName = true;
	const Array<OutputLine> status_lines = DescribeStatus(scan);
	REQUIRE(status_lines.Size() == 2);
	CHECK(FormatOutputLine(status_lines[0]).View() == "opened A.txt for add\n");
	CHECK(status_lines[1].Detail.View().StartsWith("bad-name"));

	ChangeRecord change;
	change.Change = ChangeId(9);
	change.UserName = "ann";
	change.WorkspaceName = "ann-mac";
	change.Time = 0;
	change.Description = "Fix the thing\nwith details";
	const Array<OutputLine> log_lines = DescribeLog(Span<const ChangeRecord>(&change, 1));
	REQUIRE(log_lines.Size() == 1);
	CHECK(FormatOutputLine(log_lines[0]).View() == "change 9 1970-01-01 00:00:00 by ann@ann-mac 'Fix the thing'\n");

	SubmitChangeResult submitted;
	submitted.Change = ChangeId(9);
	submitted.Files.PushBack(SubmittedFile{String("A.txt"), EFileAction::Add, FileType::Default(EFileTypeBase::Text), ContentHash(), 5});
	const Array<OutputLine> submit_lines = DescribeSubmitResult(submitted);
	REQUIRE(submit_lines.Size() == 2);
	CHECK(FormatOutputLine(submit_lines[0]).View() == "add A.txt @9 Text 5 B\n");
	CHECK(submit_lines[1].State.View() == "change");
	CHECK(submit_lines[1].Path.View() == "9");
}

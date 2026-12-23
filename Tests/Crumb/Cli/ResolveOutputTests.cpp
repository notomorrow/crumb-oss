// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Crumb/Cli/CliOutput.hpp>
#include <Crumb/Cli/DiffApplet.hpp>
#include <Crumb/Cli/ResolveApplet.hpp>

using namespace CR;
using namespace CR::Cli;

TEST_CASE("resolve and diff find their applets by name")
{
	CHECK(FindApplet("resolve") == &GetAppletInfo<ResolveApplet>());
	CHECK(FindApplet("diff") == &GetAppletInfo<DiffApplet>());
}

TEST_CASE("Sync prints needs-resolve lines for opened files it passed over")
{
	SyncFilesResult result;
	result.Target = ChangeId(7);
	SyncFileAction& marked = result.Files.EmplaceBack();
	marked.StreamPath = String("Source/Main.cpp");
	marked.Action = ESyncAction::SkipOpened;
	marked.Opened = EOpenedSyncOutcome::NeedsResolve;
	marked.Reason = String("opened at base 3, now needs resolve against 7");
	SyncFileAction& deleted = result.Files.EmplaceBack();
	deleted.StreamPath = String("Old.txt");
	deleted.Action = ESyncAction::SkipOpened;
	deleted.Opened = EOpenedSyncOutcome::DeletedAtTarget;
	result.ScheduleError = String("lost");

	const Array<OutputLine> lines = DescribeSyncResult(result);
	REQUIRE(lines.Size() == 4);
	CHECK(FormatOutputLine(lines[0]).View() == "needs-resolve Source/Main.cpp opened at base 3, now needs resolve against 7\n");
	CHECK(lines[1].State.View() == "deleted-opened");
	CHECK(lines[2].State.View() == "warning");
	CHECK(lines[3].State.View() == "synced");
}

TEST_CASE("Submit prints the unchanged files it reverted")
{
	SubmitChangeResult result;
	result.Change = ChangeId(4);
	SubmittedFile& file = result.Files.EmplaceBack();
	file.StreamPath = String("A.txt");
	file.Action = EFileAction::Edit;
	result.Unchanged.PushBack(String("B.txt"));

	const Array<OutputLine> lines = DescribeSubmitResult(result);
	REQUIRE(lines.Size() == 3);
	CHECK(lines[0].State.View() == "edit");
	CHECK(FormatOutputLine(lines[1]).View() == "reverted B.txt unchanged, left out of the change\n");
	CHECK(lines[2].State.View() == "change");
}

TEST_CASE("Resolve prints one line per file with how it settled or what to do")
{
	ResolveFilesResult result;
	ResolvedFile& merged = result.Files.EmplaceBack();
	merged.StreamPath = String("A.txt");
	merged.LocalStreamPath = String("A.txt");
	merged.How = EResolveType::Merged;
	merged.BaseChange = ChangeId(1);
	merged.TheirsChange = ChangeId(2);
	ResolvedFile& conflicts = result.Files.EmplaceBack();
	conflicts.StreamPath = String("B.txt");
	conflicts.LocalStreamPath = String("Moved/B.txt");
	conflicts.Outcome = EResolveOutcome::Conflicts;
	conflicts.Detail = String("1 conflict(s)");

	const Array<OutputLine> lines = DescribeResolveResult(result);
	REQUIRE(lines.Size() == 2);
	CHECK(FormatOutputLine(lines[0]).View() == "resolved A.txt merged @1 onto @2\n");
	CHECK(FormatOutputLine(lines[1]).View() == "conflicts B.txt 1 conflict(s) (local file Moved/B.txt)\n");

	const Array<OutputLine> none = DescribeResolveResult(ResolveFilesResult());
	REQUIRE(none.Size() == 1);
	CHECK(none[0].Detail.View() == "no opened file needs resolve");

	CHECK(GetResolveOutcomeWord(EResolveOutcome::TheirsDeleted) == "deleted-at-head");
	CHECK(GetOpenedSyncWord(EOpenedSyncOutcome::AddedAtTarget) == "added-opened");
}

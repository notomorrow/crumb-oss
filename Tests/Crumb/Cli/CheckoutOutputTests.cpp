// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Applet/Applet.hpp>
#include <Crumb/Cli/ChangeApplet.hpp>
#include <Crumb/Cli/CheckoutApplet.hpp>
#include <Crumb/Cli/CliOutput.hpp>
#include <Crumb/Cli/DeleteApplet.hpp>
#include <Crumb/Cli/EditApplet.hpp>
#include <Crumb/Cli/LockApplet.hpp>
#include <Crumb/Cli/LogoutApplet.hpp>
#include <Crumb/Cli/MoveApplet.hpp>
#include <Crumb/Cli/OpenedApplet.hpp>
#include <Crumb/Cli/ReconcileApplet.hpp>
#include <Crumb/Cli/UnlockApplet.hpp>

using namespace CR;
using namespace CR::Cli;

namespace {

OpenedRecord MakeOpenedRecord(StringView path, EFileAction action)
{
	OpenedRecord record;
	record.StreamPath = path;
	record.Action = action;
	record.WorkspaceName = "ann-mac";
	record.UserName = "ann";

	return record;
}

} // namespace

TEST_CASE("Every step 4 command finds its applet by name, edit included")
{
	CHECK(FindApplet("checkout") == &GetAppletInfo<CheckoutApplet>());
	CHECK(FindApplet("edit") == &GetAppletInfo<EditApplet>());
	CHECK(FindApplet("delete") == &GetAppletInfo<DeleteApplet>());
	CHECK(FindApplet("move") == &GetAppletInfo<MoveApplet>());
	CHECK(FindApplet("change") == &GetAppletInfo<ChangeApplet>());
	CHECK(FindApplet("lock") == &GetAppletInfo<LockApplet>());
	CHECK(FindApplet("unlock") == &GetAppletInfo<UnlockApplet>());
	CHECK(FindApplet("opened") == &GetAppletInfo<OpenedApplet>());
	CHECK(FindApplet("reconcile") == &GetAppletInfo<ReconcileApplet>());
	CHECK(FindApplet("logout") == &GetAppletInfo<LogoutApplet>());
}

TEST_CASE("A checkout prints opened files, who holds a refused lock and since when, and why files were skipped")
{
	CheckoutResult result;
	OpenedRecord& opened = result.Opened.EmplaceBack(MakeOpenedRecord("Doc.txt", EFileAction::Edit));
	opened.Change = PendingChangeId(31);
	OpenedRecord& locked = result.Refused.EmplaceBack(MakeOpenedRecord("Hero.bin", EFileAction::Edit));
	locked.Refusal = EErrorCode::LockedByOther;
	locked.LockUserName = "bob";
	locked.LockWorkspaceName = "bob-pc";
	locked.LockTime = 0;
	OpenedRecord& stale = result.Refused.EmplaceBack(MakeOpenedRecord("Map.level", EFileAction::Edit));
	stale.Refusal = EErrorCode::OutOfDate;
	stale.HeadChange = ChangeId(12);
	result.Skipped.PushBack(SkippedFile{String("Nope.txt"), String("not in the workspace's have list")});
	result.Synced.PushBack(String("Map.level"));

	const Array<OutputLine> lines = DescribeCheckoutResult(result);
	REQUIRE(lines.Size() == 5);
	CHECK(FormatOutputLine(lines[0]).View() == "synced Map.level brought to head before checkout\n");
	CHECK(FormatOutputLine(lines[1]).View() == "edit Doc.txt in p31\n");
	CHECK(FormatOutputLine(lines[2]).View() == "refused Hero.bin locked by bob@bob-pc since 1970-01-01 00:00:00\n");
	CHECK(lines[3].Detail.View().Contains("@12"));
	CHECK(FormatOutputLine(lines[4]).View() == "skipped Nope.txt not in the workspace's have list\n");
}

TEST_CASE("Opened files print their change, move, lock and resolve, and whose they are with -All")
{
	OpenedRecord target = MakeOpenedRecord("New.txt", EFileAction::MoveAdd);
	target.MoveSource = "Old.txt";
	target.bLocked = true;
	OpenedRecord other = MakeOpenedRecord("Doc.txt", EFileAction::Edit);
	other.bNeedsResolve = true;
	other.LockWorkspaceName = "bob-pc";
	other.LockUserName = "bob";
	const OpenedRecord records[] = {target, other};

	const Array<OutputLine> mine = DescribeOpenedList(Span<const OpenedRecord>(records, 2), false);
	REQUIRE(mine.Size() == 2);
	CHECK(FormatOutputLine(mine[0]).View() == "moveadd New.txt in default, moved from Old.txt, locked\n");
	CHECK(FormatOutputLine(mine[1]).View() == "edit Doc.txt in default, needs resolve, locked by bob@bob-pc\n");

	const Array<OutputLine> all = DescribeOpenedList(Span<const OpenedRecord>(records, 2), true);
	CHECK(all[0].Detail.View().StartsWith("ann@ann-mac in default"));

	UnlockFilesResult unlocked;
	OpenedRecord& broken = unlocked.Broken.EmplaceBack(MakeOpenedRecord("Hero.bin", EFileAction::Edit));
	broken.WorkspaceName = "bob-pc";
	broken.UserName = "bob";
	const Array<OutputLine> unlock_lines = DescribeUnlockResult(unlocked);
	REQUIRE(unlock_lines.Size() == 1);
	CHECK(FormatOutputLine(unlock_lines[0]).View() == "broken Hero.bin reverted the edit bob@bob-pc had open\n");
}

TEST_CASE("Pending changes, reverts, reconcile previews and status print one line each")
{
	PendingChangeRecord change;
	change.Change = PendingChangeId(31);
	change.UserName = "ann";
	change.WorkspaceName = "ann-mac";
	change.OpenedCount = 2;
	change.Description = "Hero rework\nmore";
	const Array<OutputLine> changes = DescribePendingChanges(Span<const PendingChangeRecord>(&change, 1), 3);
	REQUIRE(changes.Size() == 2);
	CHECK(FormatOutputLine(changes[0]).View() == "change default 3 file(s)\n");
	CHECK(FormatOutputLine(changes[1]).View() == "change p31 2 file(s) by ann@ann-mac since 1970-01-01 00:00:00 'Hero rework'\n");
	CHECK(DescribePendingChanges(Span<const PendingChangeRecord>(), 0).IsEmpty());

	RevertFilesResult reverted;
	reverted.Reverted.PushBack(RevertedFile{String("Doc.txt"), EFileAction::Edit, true});
	reverted.Skipped.PushBack(SkippedFile{String("Map.txt"), String("differs from its have revision")});
	const Array<OutputLine> revert_lines = DescribeRevertFilesResult(reverted);
	REQUIRE(revert_lines.Size() == 2);
	CHECK(FormatOutputLine(revert_lines[0]).View() == "reverted Doc.txt was opened for edit, restored from the server\n");
	CHECK(revert_lines[1].State.View() == "skipped");

	ReconcileResult reconcile;
	reconcile.bPreview = true;
	ReconcileEntry& entry = reconcile.Planned.EmplaceBack();
	entry.StreamPath = "Gone.txt";
	entry.Action = EFileAction::Delete;
	ReconcileEntry& source = reconcile.Planned.EmplaceBack();
	source.StreamPath = "Sample/GameSettings.cdf";
	source.Action = EFileAction::MoveDelete;
	source.MoveTarget = "Sample/Misc/GameSettings.cdf";
	ReconcileEntry& target = reconcile.Planned.EmplaceBack();
	target.StreamPath = "Sample/Misc/GameSettings.cdf";
	target.Action = EFileAction::MoveAdd;
	target.MoveSource = "Sample/GameSettings.cdf";
	const Array<OutputLine> reconcile_lines = DescribeReconcileResult(reconcile);
	REQUIRE(reconcile_lines.Size() == 3);
	CHECK(FormatOutputLine(reconcile_lines[0]).View() == "delete Gone.txt would open\n");
	CHECK(FormatOutputLine(reconcile_lines[1]).View() == "movedelete Sample/GameSettings.cdf would open, moved to Sample/Misc/GameSettings.cdf\n");
	CHECK(FormatOutputLine(reconcile_lines[2]).View() == "moveadd Sample/Misc/GameSettings.cdf would open, moved from Sample/GameSettings.cdf\n");

	WorkspaceScan scan;
	WorkspaceFileStatus& opened = scan.Files.EmplaceBack();
	opened.StreamPath = "Hero.bin";
	opened.State = EWorkspaceFileState::Opened;
	opened.bDiffersFromBase = true;
	opened.bNeedsResolve = true;
	OpenedRow row;
	row.Action = EFileAction::Edit;
	row.PendingChange = PendingChangeId(4);
	row.bLocked = true;
	opened.Opened = row;
	WorkspaceFileStatus& hijacked = scan.Files.EmplaceBack();
	hijacked.StreamPath = "Doc.txt";
	hijacked.State = EWorkspaceFileState::Hijacked;
	WorkspaceFileStatus& moved_from = scan.Files.EmplaceBack();
	moved_from.StreamPath = "Sample/GameSettings.cdf";
	moved_from.State = EWorkspaceFileState::Missing;
	moved_from.MoveTarget = "Sample/Misc/GameSettings.cdf";
	WorkspaceFileStatus& moved_to = scan.Files.EmplaceBack();
	moved_to.StreamPath = "Sample/Misc/GameSettings.cdf";
	moved_to.State = EWorkspaceFileState::Untracked;
	moved_to.MoveSource = "Sample/GameSettings.cdf";
	WorkspaceFileStatus& missing = scan.Files.EmplaceBack();
	missing.StreamPath = "Gone.txt";
	missing.State = EWorkspaceFileState::Missing;
	const Array<OutputLine> status = DescribeWorkspaceStatus(scan);
	REQUIRE(status.Size() == 5);
	CHECK(FormatOutputLine(status[0]).View() == "opened Hero.bin for edit in p4, locked, needs resolve\n");
	CHECK(FormatOutputLine(status[1]).View() == "hijacked Doc.txt changed without checkout\n");
	CHECK(FormatOutputLine(status[2]).View() == "missing Sample/GameSettings.cdf moved to Sample/Misc/GameSettings.cdf\n");
	CHECK(FormatOutputLine(status[3]).View() == "untracked Sample/Misc/GameSettings.cdf moved from Sample/GameSettings.cdf\n");
	CHECK(FormatOutputLine(status[4]).View() == "missing Gone.txt\n");
}

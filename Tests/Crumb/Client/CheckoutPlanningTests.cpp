// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/OpeningSupport.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/ReconcileFiles.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Shared/TempPath.hpp>

#include "ClientTestSupport.hpp"

using namespace CR;

namespace {

Workspace MakePlanningWorkspace(const TempPath& folder)
{
	WorkspaceConfig config;
	config.Server = "127.0.0.1:2786";
	config.Name = "checkout-plan";
	config.Stream = "//Game/Main";
	REQUIRE(config.View.AddLine("...").has_value());
	Result<Workspace> created = Workspace::Create(folder.View(), config);
	REQUIRE(created.has_value());

	return std::move(*created);
}


void AddHaveFile(Workspace& workspace, StringView path, uint64 change, EFileTypeBase base = EFileTypeBase::Text)
{
	WriteTestText(JoinPath(workspace.GetRoot(), path).View(), path);
	HaveRow row;
	row.Path = path;
	row.Change = ChangeId(change);
	row.Type = FileType::Default(base);
	REQUIRE(workspace.GetHaveList().Upsert(Span<const HaveRow>(&row, 1)).has_value());
}

void AddOpenedRow(Workspace& workspace, StringView path, EFileAction action, uint64 pending = 0)
{
	OpenedRow row;
	row.Path = path;
	row.Action = action;
	row.Type = FileType::Default(EFileTypeBase::Text);
	row.PendingChange = PendingChangeId(pending);
	REQUIRE(workspace.GetHaveList().UpdateOpened(Span<const OpenedRow>(&row, 1), Span<const String>()).has_value());
}


WorkspaceFileStatus& AddMissingFile(WorkspaceScan& scan, StringView path, StringView moved_to = {})
{
	WorkspaceFileStatus& file = scan.Files.EmplaceBack();
	file.StreamPath = path;
	file.State = EWorkspaceFileState::Missing;
	file.MoveTarget = moved_to;
	HaveRow have;
	have.Path = path;
	have.Change = ChangeId(3);
	have.Type = FileType::Default(EFileTypeBase::Binary);
	have.Size = 10;
	file.Have = have;

	return file;
}

WorkspaceFileStatus& AddUntrackedFile(WorkspaceScan& scan, StringView path, StringView moved_from = {})
{
	WorkspaceFileStatus& file = scan.Files.EmplaceBack();
	file.StreamPath = path;
	file.LocalPath = path;
	file.State = EWorkspaceFileState::Untracked;
	file.bOnDisk = true;
	file.Size = 10;
	file.MoveSource = moved_from;

	return file;
}


const ReconcileEntry& PlannedFor(const Array<ReconcileEntry>& planned, StringView path)
{
	for (const ReconcileEntry& entry : planned)
	{
		if (entry.StreamPath.View() == path)
		{
			return entry;
		}
	}

	FAIL(ToTestText(Format("{} was not planned", path).View()));

	return planned[0];
}

Array<String> MatchedPaths(Workspace& workspace, std::initializer_list<const char*> arguments, bool include_opened_only, Array<SkippedFile>& out_skipped)
{
	Array<String> paths;

	for (const char* argument : arguments)
	{
		paths.PushBack(String(argument));
	}

	ClientResult<Array<MatchedFile>> matched = MatchWorkspaceFiles(workspace, Span<const String>(paths.Data(), paths.Size()), workspace.GetRoot(), include_opened_only, out_skipped);
	REQUIRE(matched.has_value());
	Array<String> found;

	for (const MatchedFile& file : *matched)
	{
		found.PushBack(file.StreamPath);
	}

	return found;
}

} // namespace

TEST_CASE("Pending changes read and print as p31, and default names change 0")
{
	CHECK(*ParsePendingChangeId("p31") == PendingChangeId(31));
	CHECK(*ParsePendingChangeId("P7") == PendingChangeId(7));
	CHECK(*ParsePendingChangeId("default") == kDefaultPendingChange);
	CHECK(*ParsePendingChangeId("Default") == kDefaultPendingChange);
	CHECK(*ParsePendingChangeId("p0") == kDefaultPendingChange);
	CHECK_FALSE(ParsePendingChangeId("31").has_value());
	CHECK_FALSE(ParsePendingChangeId("p").has_value());
	CHECK_FALSE(ParsePendingChangeId("p3x").has_value());
	CHECK_FALSE(ParsePendingChangeId("p99999999999999999999").has_value());
	CHECK(FormatPendingChangeId(PendingChangeId(31)) == "p31");
	CHECK(FormatPendingChangeId(kDefaultPendingChange) == "default");
}

TEST_CASE("Path arguments match have rows by file, folder and pattern, and opened adds only when asked")
{
	const TempPath folder("PlanMatch", true);
	Workspace workspace = MakePlanningWorkspace(folder);
	AddHaveFile(workspace, "Source/Main.cpp", 3);
	AddHaveFile(workspace, "Source/Deep/Util.cpp", 3);
	AddHaveFile(workspace, "Content/Hero.level", 2, EFileTypeBase::Binary);
	WriteTestText(JoinPath(workspace.GetRoot(), "Source/New.cpp").View(), "new\n");
	AddOpenedRow(workspace, "Source/New.cpp", EFileAction::Add);
	AddOpenedRow(workspace, "Source/Main.cpp", EFileAction::Edit);

	Array<SkippedFile> skipped;
	const Array<String> by_folder = MatchedPaths(workspace, {"Source"}, false, skipped);
	REQUIRE(by_folder.Size() == 2);
	CHECK(by_folder.Contains(String("Source/Main.cpp")));
	CHECK(by_folder.Contains(String("Source/Deep/Util.cpp")));
	CHECK(skipped.IsEmpty());

	const Array<String> with_adds = MatchedPaths(workspace, {"Source/..."}, true, skipped);
	CHECK(with_adds.Size() == 3);
	CHECK(with_adds.Contains(String("Source/New.cpp")));

	const Array<String> pattern = MatchedPaths(workspace, {"*.level", "source/main.CPP", "Source/Main.cpp"}, false, skipped);
	REQUIRE(pattern.Size() == 1);
	CHECK(pattern[0] == "Source/Main.cpp");
	CHECK(skipped.Size() == 1);
	skipped.Clear();

	const Array<String> nested = MatchedPaths(workspace, {".../*.level"}, false, skipped);
	REQUIRE(nested.Size() == 1);
	CHECK(nested[0] == "Content/Hero.level");

	const Array<String> missing = MatchedPaths(workspace, {"Nope.txt", "Source/New.cpp", "Nothing/..."}, false, skipped);
	CHECK(missing.IsEmpty());
	REQUIRE(skipped.Size() == 3);
	CHECK(skipped[0].Reason.View().Contains("have list"));
	CHECK(skipped[1].Reason.View().Contains("opened for"));
	CHECK(skipped[2].Reason.View().Contains("no file"));
}

TEST_CASE("A move plans one file, a file into a folder, and every file under a folder")
{
	const TempPath folder("PlanMove", true);
	Workspace workspace = MakePlanningWorkspace(folder);
	AddHaveFile(workspace, "Art/Hero.png", 4, EFileTypeBase::Binary);
	AddHaveFile(workspace, "Art/Maps/One.level", 4, EFileTypeBase::Binary);
	AddHaveFile(workspace, "Art/Maps/Two.level", 5, EFileTypeBase::Binary);
	AddHaveFile(workspace, "Art/Gone.png", 4, EFileTypeBase::Binary);
	AddOpenedRow(workspace, "Art/Gone.png", EFileAction::Delete);
	REQUIRE(CreateFolders(JoinPath(workspace.GetRoot(), "Shared").View()).has_value());

	MoveOptions single;
	single.Source = "Art/Hero.png";
	single.Target = "Art/Player.png";
	single.CurrentFolder = workspace.GetRoot();
	ClientResult<MovePlan> one = PlanMoveFiles(workspace, single);
	REQUIRE(one.has_value());
	REQUIRE(one->Moves.Size() == 1);
	CHECK(one->Moves[0].SourcePath == "Art/Hero.png");
	CHECK(one->Moves[0].SourceBaseChange == ChangeId(4));
	CHECK(one->Moves[0].TargetPath == "Art/Player.png");
	CHECK(one->Moves[0].Type == FileType::Default(EFileTypeBase::Binary));
	CHECK_FALSE(one->Moves[0].bTypeFromUser);

	MoveOptions into;
	into.Source = "Art/Hero.png";
	into.Target = "Shared";
	into.CurrentFolder = workspace.GetRoot();
	ClientResult<MovePlan> folder_target = PlanMoveFiles(workspace, into);
	REQUIRE(folder_target.has_value());
	CHECK(folder_target->Moves[0].TargetPath == "Shared/Hero.png");

	MoveOptions tree;
	tree.Source = "Art/...";
	tree.Target = "Assets/Art/...";
	tree.CurrentFolder = workspace.GetRoot();
	ClientResult<MovePlan> many = PlanMoveFiles(workspace, tree);
	REQUIRE(many.has_value());
	REQUIRE(many->Moves.Size() == 3);
	CHECK(many->Moves[0].TargetPath == "Assets/Art/Hero.png");
	CHECK(many->Moves[1].TargetPath == "Assets/Art/Maps/One.level");
	CHECK(many->Moves[2].SourceBaseChange == ChangeId(5));
	REQUIRE(many->Skipped.Size() == 1);
	CHECK(many->Skipped[0].Path == "Art/Gone.png");

	MoveOptions case_only;
	case_only.Source = "Art/Hero.png";
	case_only.Target = "Art/HERO.png";
	case_only.CurrentFolder = workspace.GetRoot();
	ClientResult<MovePlan> renamed = PlanMoveFiles(workspace, case_only);
	REQUIRE(renamed.has_value());
	CHECK(renamed->Moves[0].TargetPath == "Art/HERO.png");

	MoveOptions half;
	half.Source = "Art/...";
	half.Target = "Assets";
	half.CurrentFolder = workspace.GetRoot();
	CHECK_FALSE(PlanMoveFiles(workspace, half).has_value());

	MoveOptions deleted;
	deleted.Source = "Art/Gone.png";
	deleted.Target = "Art/Back.png";
	deleted.CurrentFolder = workspace.GetRoot();
	CHECK_FALSE(PlanMoveFiles(workspace, deleted).has_value());

	MoveOptions unknown;
	unknown.Source = "Art/None.png";
	unknown.Target = "Art/Other.png";
	unknown.CurrentFolder = workspace.GetRoot();
	CHECK_FALSE(PlanMoveFiles(workspace, unknown).has_value());
}

TEST_CASE("Reconcile plans edits for hijacked files, deletes for missing ones and adds for untracked ones")
{
	WorkspaceScan scan;
	WorkspaceFileStatus& hijacked = scan.Files.EmplaceBack();
	hijacked.StreamPath = "A.txt";
	hijacked.LocalPath = "A.txt";
	hijacked.State = EWorkspaceFileState::Hijacked;
	HaveRow have;
	have.Path = "A.txt";
	have.Change = ChangeId(6);
	have.Type = FileType::Default(EFileTypeBase::Binary);
	hijacked.Have = have;
	WorkspaceFileStatus& missing = scan.Files.EmplaceBack();
	missing.StreamPath = "B.txt";
	missing.State = EWorkspaceFileState::Missing;
	have.Path = "B.txt";
	have.Change = ChangeId(2);
	missing.Have = have;
	WorkspaceFileStatus& untracked = scan.Files.EmplaceBack();
	untracked.StreamPath = "C.txt";
	untracked.LocalPath = "C.txt";
	untracked.State = EWorkspaceFileState::Untracked;
	WorkspaceFileStatus& bad = scan.Files.EmplaceBack();
	bad.StreamPath = "D#1.txt";
	bad.State = EWorkspaceFileState::Untracked;
	bad.bBadName = true;
	WorkspaceFileStatus& opened = scan.Files.EmplaceBack();
	opened.StreamPath = "E.txt";
	opened.State = EWorkspaceFileState::Opened;

	Array<SkippedFile> skipped;
	const Array<ReconcileEntry> planned = PlanReconcile(scan, skipped);
	REQUIRE(planned.Size() == 3);
	CHECK(planned[0].Action == EFileAction::Edit);
	CHECK(planned[0].BaseChange == ChangeId(6));
	CHECK(planned[0].Type == FileType::Default(EFileTypeBase::Binary));
	CHECK(planned[1].Action == EFileAction::Delete);
	CHECK(planned[1].BaseChange == ChangeId(2));
	CHECK(planned[2].Action == EFileAction::Add);
	CHECK(planned[2].BaseChange == ChangeId(0));
	REQUIRE(skipped.Size() == 1);
	CHECK(skipped[0].Path == "D#1.txt");
}

TEST_CASE("Reconcile plans the files status paired as a move, and a pairing only one side names as a delete and an add")
{
	WorkspaceScan scan;
	AddMissingFile(scan, "Sample/GameSettings.cdf", "Sample/Misc/GameSettings.cdf");
	AddUntrackedFile(scan, "Sample/Misc/GameSettings.cdf", "Sample/GameSettings.cdf");
	AddMissingFile(scan, "Gone.dat", "Elsewhere.dat");
	AddUntrackedFile(scan, "Elsewhere.dat");
	AddMissingFile(scan, "Old.dat");
	AddUntrackedFile(scan, "New.dat", "Old.dat");
	AddUntrackedFile(scan, "Orphan.dat", "Nowhere.dat");

	Array<SkippedFile> skipped;
	const Array<ReconcileEntry> planned = PlanReconcile(scan, skipped);
	CHECK(skipped.IsEmpty());
	REQUIRE(planned.Size() == scan.Files.Size());

	const ReconcileEntry& source = PlannedFor(planned, "Sample/GameSettings.cdf");
	CHECK(source.Action == EFileAction::MoveDelete);
	CHECK(source.MoveTarget == "Sample/Misc/GameSettings.cdf");
	CHECK(source.BaseChange == ChangeId(3));
	const ReconcileEntry& target = PlannedFor(planned, "Sample/Misc/GameSettings.cdf");
	CHECK(target.Action == EFileAction::MoveAdd);
	CHECK(target.MoveSource == "Sample/GameSettings.cdf");
	CHECK(target.BaseChange == ChangeId(3));
	CHECK(target.Type == FileType::Default(EFileTypeBase::Binary));

	CHECK(PlannedFor(planned, "Gone.dat").Action == EFileAction::Delete);
	CHECK(PlannedFor(planned, "Gone.dat").MoveTarget.IsEmpty());
	CHECK(PlannedFor(planned, "Elsewhere.dat").Action == EFileAction::Add);
	CHECK(PlannedFor(planned, "Old.dat").Action == EFileAction::Delete);
	CHECK(PlannedFor(planned, "New.dat").Action == EFileAction::Add);
	CHECK(PlannedFor(planned, "New.dat").MoveSource.IsEmpty());
	CHECK(PlannedFor(planned, "Orphan.dat").Action == EFileAction::Add);
}

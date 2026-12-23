// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "ClientTestSupport.hpp"
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/DiffFiles.hpp>
#include <Crumb/Client/ListOpened.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/ResolveFiles.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <algorithm>

using namespace CR;

namespace {

String LocalPath(TestWorkspace& workspace, StringView stream_path)
{
	return JoinPath(workspace.Local.GetRoot(), stream_path);
}

String ReadText(TestWorkspace& workspace, StringView stream_path)
{
	const ByteBuffer bytes = ReadTestBytes(LocalPath(workspace, stream_path).View());

	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

void WriteText(TestWorkspace& workspace, StringView stream_path, StringView text)
{
	WriteTestText(LocalPath(workspace, stream_path).View(), text);
}

bool IsReadOnly(TestWorkspace& workspace, StringView stream_path)
{
	const Result<bool> read_only = IsFileReadOnly(LocalPath(workspace, stream_path).View());

	return read_only.has_value() && *read_only;
}

Array<String> ToList(std::initializer_list<const char*> paths)
{
	Array<String> list;

	for (const char* path : paths)
	{
		list.PushBack(String(path));
	}

	return list;
}

void AddPaths(TestWorkspace& workspace, std::initializer_list<const char*> paths, Optional<FileType> type = {})
{
	const Array<String> list = ToList(paths);
	AddFilesOptions options;
	options.Paths = Span<const String>(list.Data(), list.Size());
	options.CurrentFolder = workspace.Local.GetRoot();
	options.Type = type;
	ClientResult<AddFilesResult> added = AddFiles(workspace.Local, workspace.Session, options);

	if (!added)
	{
		FAIL(ToTestText(added.error().Message()));
	}
}

void Checkout(TestWorkspace& workspace, std::initializer_list<const char*> paths)
{
	const Array<String> list = ToList(paths);
	CheckoutOptions options;
	options.Paths = Span<const String>(list.Data(), list.Size());
	options.CurrentFolder = workspace.Local.GetRoot();
	ClientResult<CheckoutResult> opened = CheckoutFiles(workspace.Local, workspace.Session, options);

	if (!opened)
	{
		FAIL(ToTestText(opened.error().Message()));
	}

	REQUIRE(opened->Refused.IsEmpty());
	REQUIRE(opened->Opened.Size() == list.Size());
}

ClientResult<SubmitChangeResult> TrySubmit(TestWorkspace& workspace, StringView description, bool keep_unchanged = false)
{
	SubmitOptions options;
	options.Description = description;
	options.bKeepUnchanged = keep_unchanged;

	return SubmitChange(workspace.Local, workspace.Session, options);
}

SubmitChangeResult Submit(TestWorkspace& workspace, StringView description)
{
	ClientResult<SubmitChangeResult> submitted = TrySubmit(workspace, description);

	if (!submitted)
	{
		FAIL(ToTestText(submitted.error().Message()));
	}

	return std::move(*submitted);
}

SyncFilesResult Sync(TestWorkspace& workspace)
{
	SyncOptions options;
	ClientResult<SyncFilesResult> synced = SyncFiles(workspace.Local, workspace.Session, nullptr, options);

	if (!synced)
	{
		FAIL(ToTestText(synced.error().Message()));
	}

	return std::move(*synced);
}

ResolveFilesResult Resolve(TestWorkspace& workspace, EResolveMode mode, std::initializer_list<const char*> paths = {}, StringView tool = {})
{
	const Array<String> list = ToList(paths);
	ResolveOptions options;
	options.Paths = Span<const String>(list.Data(), list.Size());
	options.CurrentFolder = workspace.Local.GetRoot();
	options.Mode = mode;
	options.MergeTool = tool;
	ClientResult<ResolveFilesResult> resolved = ResolveFiles(workspace.Local, workspace.Session, options);

	if (!resolved)
	{
		FAIL(ToTestText(resolved.error().Message()));
	}

	return std::move(*resolved);
}

const ResolvedFile* FindResolved(const ResolveFilesResult& result, StringView path)
{
	for (const ResolvedFile& file : result.Files)
	{
		if (file.StreamPath.View() == path)
		{
			return &file;
		}
	}

	return nullptr;
}

const SyncFileAction* FindSynced(const SyncFilesResult& result, StringView path)
{
	for (const SyncFileAction& file : result.Files)
	{
		if (file.StreamPath.View() == path)
		{
			return &file;
		}
	}

	return nullptr;
}

OpenedRow GetOpened(TestWorkspace& workspace, StringView path)
{
	const Result<Optional<OpenedRow>> opened = workspace.Local.GetHaveList().FindOpened(path);
	REQUIRE(opened.has_value());
	REQUIRE(opened->HasValue());

	return **opened;
}

size_t CountOpened(TestWorkspace& workspace)
{
	const Result<Array<OpenedRow>> opened = workspace.Local.GetHaveList().GetOpened();
	REQUIRE(opened.has_value());

	return opened->Size();
}


void CheckSameTrees(TestWorkspace& left, TestWorkspace& right)
{
	const StringView skipped[] = {".crumb"};
	Array<ListedFile> left_files;
	Array<ListedFile> right_files;
	REQUIRE(ListFiles(left.Local.GetRoot(), Span<const StringView>(skipped, 1), left_files).has_value());
	REQUIRE(ListFiles(right.Local.GetRoot(), Span<const StringView>(skipped, 1), right_files).has_value());
	auto by_path = [](const ListedFile& a, const ListedFile& b) {
		return a.Path.View() < b.Path.View();
	};
	std::sort(left_files.begin(), left_files.end(), by_path);
	std::sort(right_files.begin(), right_files.end(), by_path);
	REQUIRE(left_files.Size() == right_files.Size());

	for (size_t index = 0; index < left_files.Size(); ++index)
	{
		CHECK_MESSAGE(left_files[index].Path.View() == right_files[index].Path.View(), ToTestText(left_files[index].Path.View()), " vs ", ToTestText(right_files[index].Path.View()));
		CHECK(HaveSameBytes(
			ReadTestBytes(JoinPath(left.Local.GetRoot(), left_files[index].Path.View()).View()),
			ReadTestBytes(JoinPath(right.Local.GetRoot(), right_files[index].Path.View()).View())));
	}
}

String NumberedLines(StringView prefix, uint32 count)
{
	String text;

	for (uint32 line = 1; line <= count; ++line)
	{
		text.Append(Format("{} line {}\n", prefix, line).View());
	}

	return text;
}


String ReplaceLine(StringView text, uint32 number, StringView replacement)
{
	String result;
	uint32 line = 1;
	size_t start = 0;

	while (start < text.Size())
	{
		size_t end = text.Substring(start).Find('\n');
		end = end == kInvalidIndex ? text.Size() : start + end + 1;
		result.Append(line == number ? Format("{}\n", replacement).View() : text.Substring(start, end - start));
		start = end;
		++line;
	}

	return result;
}


struct TwoWorkspaces
{
	TestWorkspace First;
	TestWorkspace Second;
};

TwoWorkspaces MakeTwo(TestServer& server)
{
	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());

	return TwoWorkspaces{std::move(first), std::move(second)};
}

} // namespace

TEST_CASE("Edits, deletes, moves and a case-only rename submit and sync into another workspace")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TwoWorkspaces two = MakeTwo(server);
	WriteText(two.First, "Edit.txt", "before\n");
	WriteText(two.First, "Gone.txt", "to be deleted\n");
	WriteText(two.First, "Moving.txt", "on the move\n");
	WriteText(two.First, "readme.txt", "read me\n");
	AddPaths(two.First, {"Edit.txt", "Gone.txt", "Moving.txt", "readme.txt"});
	Submit(two.First, "first");
	Sync(two.Second);
	CheckSameTrees(two.First, two.Second);

	Checkout(two.First, {"Edit.txt"});
	CHECK_FALSE(IsReadOnly(two.First, "Edit.txt"));
	WriteText(two.First, "Edit.txt", "after\n");
	const SubmitChangeResult edited = Submit(two.First, "edit");
	REQUIRE(edited.Files.Size() == 1);
	CHECK(edited.Files[0].Action == EFileAction::Edit);
	CHECK(IsReadOnly(two.First, "Edit.txt"));
	CHECK(CountOpened(two.First) == 0);
	const Result<Optional<HaveRow>> edit_have = two.First.Local.GetHaveList().Find("Edit.txt");
	REQUIRE(edit_have.has_value());
	REQUIRE(edit_have->HasValue());
	CHECK((*edit_have)->Change == edited.Change);
	Sync(two.Second);
	CHECK(ReadText(two.Second, "Edit.txt").View() == "after\n");
	CheckSameTrees(two.First, two.Second);

	const Array<String> gone = ToList({"Gone.txt"});
	DeleteOptions delete_options;
	delete_options.Paths = Span<const String>(gone.Data(), gone.Size());
	delete_options.CurrentFolder = two.First.Local.GetRoot();
	REQUIRE(DeleteFiles(two.First.Local, two.First.Session, delete_options).has_value());
	const SubmitChangeResult deleted = Submit(two.First, "delete");
	REQUIRE(deleted.Files.Size() == 1);
	CHECK(deleted.Files[0].Action == EFileAction::Delete);
	const Result<Optional<HaveRow>> gone_have = two.First.Local.GetHaveList().Find("Gone.txt");
	REQUIRE(gone_have.has_value());
	CHECK_FALSE(gone_have->HasValue());
	Sync(two.Second);
	CHECK_FALSE(FileExists(LocalPath(two.Second, "Gone.txt").View()));
	CheckSameTrees(two.First, two.Second);

	MoveOptions move;
	move.Source = "Moving.txt";
	move.Target = "Moved/There.txt";
	move.CurrentFolder = two.First.Local.GetRoot();
	ClientResult<MoveResult> moved = MoveFiles(two.First.Local, two.First.Session, move);
	REQUIRE(moved.has_value());
	REQUIRE(moved->Moved.Size() == 1);
	const SubmitChangeResult move_submitted = Submit(two.First, "move");
	CHECK(move_submitted.Files.Size() == 2);
	CHECK(IsReadOnly(two.First, "Moved/There.txt"));
	Sync(two.Second);
	CHECK_FALSE(FileExists(LocalPath(two.Second, "Moving.txt").View()));
	CHECK(ReadText(two.Second, "Moved/There.txt").View() == "on the move\n");
	CheckSameTrees(two.First, two.Second);

	MoveOptions rename;
	rename.Source = "readme.txt";
	rename.Target = "README.txt";
	rename.CurrentFolder = two.First.Local.GetRoot();
	ClientResult<MoveResult> renamed = MoveFiles(two.First.Local, two.First.Session, rename);

	if (!renamed)
	{
		FAIL(ToTestText(renamed.error().Message()));
	}

	const SubmitChangeResult rename_submitted = Submit(two.First, "rename");
	REQUIRE(rename_submitted.Files.Size() == 1);
	CHECK(rename_submitted.Files[0].Action == EFileAction::MoveAdd);
	CHECK(rename_submitted.Files[0].StreamPath.View() == "README.txt");
	const Result<Optional<HaveRow>> rename_have = two.First.Local.GetHaveList().Find("readme.txt");
	REQUIRE(rename_have.has_value());
	REQUIRE(rename_have->HasValue());
	CHECK((*rename_have)->Path.View() == "README.txt");
	Sync(two.Second);
	const Result<Optional<HaveRow>> second_have = two.Second.Local.GetHaveList().Find("readme.txt");
	REQUIRE(second_have.has_value());
	REQUIRE(second_have->HasValue());
	CHECK((*second_have)->Path.View() == "README.txt");
	CheckSameTrees(two.First, two.Second);
}

TEST_CASE("Edits equal to their base are reverted rather than submitted, unless kept")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "work", server.Sub("Work").View());
	WriteText(workspace, "Same.txt", "same\n");
	WriteText(workspace, "Changed.txt", "old\n");
	AddPaths(workspace, {"Same.txt", "Changed.txt"});
	Submit(workspace, "first");

	Checkout(workspace, {"Same.txt", "Changed.txt"});
	WriteText(workspace, "Changed.txt", "new\n");
	const SubmitChangeResult submitted = Submit(workspace, "only the change");
	REQUIRE(submitted.Files.Size() == 1);
	CHECK(submitted.Files[0].StreamPath.View() == "Changed.txt");
	REQUIRE(submitted.Unchanged.Size() == 1);
	CHECK(submitted.Unchanged[0].View() == "Same.txt");
	CHECK(IsReadOnly(workspace, "Same.txt"));
	CHECK(CountOpened(workspace) == 0);

	Checkout(workspace, {"Same.txt"});
	ClientResult<SubmitChangeResult> nothing = TrySubmit(workspace, "nothing");
	REQUIRE_FALSE(nothing.has_value());
	CHECK(nothing.error().Message().Contains("reverted"));
	CHECK(CountOpened(workspace) == 0);
	CHECK(IsReadOnly(workspace, "Same.txt"));

	Checkout(workspace, {"Same.txt"});
	ClientResult<SubmitChangeResult> kept = TrySubmit(workspace, "kept", true);
	REQUIRE(kept.has_value());
	CHECK(kept->Files.Size() == 1);
	CHECK(kept->Unchanged.IsEmpty());
}

TEST_CASE("Two users edit one text file: the second is refused, syncs, resolves automatically and submits")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TwoWorkspaces two = MakeTwo(server);
	const String original = NumberedLines("shared", 12);
	WriteText(two.First, "Shared.txt", original.View());
	AddPaths(two.First, {"Shared.txt"});
	Submit(two.First, "first");
	Sync(two.Second);

	Checkout(two.First, {"Shared.txt"});
	Checkout(two.Second, {"Shared.txt"});
	const String first_text = ReplaceLine(original.View(), 2, "first changed line 2");
	const String second_text = ReplaceLine(original.View(), 10, "second changed line 10");
	WriteText(two.First, "Shared.txt", first_text.View());
	WriteText(two.Second, "Shared.txt", second_text.View());
	const SubmitChangeResult first_submit = Submit(two.First, "first edit");

	ClientResult<SubmitChangeResult> refused = TrySubmit(two.Second, "second edit");
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::OutOfDate);
	CHECK(refused.error().Message().Contains("Shared.txt"));
	CHECK(refused.error().Message().Contains("sync"));
	REQUIRE(refused.error().Paths().Size() == 1);
	CHECK(refused.error().Paths()[0].View() == "Shared.txt");

	const SyncFilesResult synced = Sync(two.Second);
	const SyncFileAction* passed = FindSynced(synced, "Shared.txt");
	REQUIRE(passed != nullptr);
	CHECK(passed->Action == ESyncAction::SkipOpened);
	CHECK(passed->Opened == EOpenedSyncOutcome::NeedsResolve);
	CHECK_MESSAGE(synced.ScheduleError.IsEmpty(), ToTestText(synced.ScheduleError.View()));
	CHECK(ReadText(two.Second, "Shared.txt").View() == second_text.View());
	const OpenedRow marked = GetOpened(two.Second, "Shared.txt");
	CHECK(marked.bNeedsResolve);
	CHECK(marked.BaseChange == ChangeId(1));
	const Result<Optional<HaveRow>> have = two.Second.Local.GetHaveList().Find("Shared.txt");
	REQUIRE(have.has_value());
	CHECK((*have)->Change == first_submit.Change);

	ClientResult<SubmitChangeResult> needs_resolve = TrySubmit(two.Second, "second edit");
	REQUIRE_FALSE(needs_resolve.has_value());
	CHECK(needs_resolve.error().Code() == EErrorCode::NeedsResolve);
	CHECK(needs_resolve.error().Message().Contains("Shared.txt"));
	CHECK(needs_resolve.error().Message().Contains("resolve"));

	const ResolveFilesResult resolved = Resolve(two.Second, EResolveMode::Auto);
	REQUIRE(resolved.Files.Size() == 1);
	CHECK(resolved.Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(resolved.Files[0].How == EResolveType::Merged);
	CHECK(resolved.Files[0].TheirsChange == first_submit.Change);
	const String merged = ReplaceLine(first_text.View(), 10, "second changed line 10");
	CHECK(ReadText(two.Second, "Shared.txt").View() == merged.View());
	CHECK_FALSE(IsReadOnly(two.Second, "Shared.txt"));
	const OpenedRow settled = GetOpened(two.Second, "Shared.txt");
	CHECK_FALSE(settled.bNeedsResolve);
	CHECK(settled.BaseChange == first_submit.Change);

	const SubmitChangeResult second_submit = Submit(two.Second, "second edit");
	CHECK(second_submit.Change == ChangeId(3));
	TestWorkspace third = CreateTestWorkspace(server, "third", server.Sub("Third").View());
	Sync(third);
	CHECK(ReadText(third, "Shared.txt").View() == merged.View());
	Sync(two.First);
	CHECK(ReadText(two.First, "Shared.txt").View() == merged.View());
}

TEST_CASE("Overlapping edits stay needing resolve under Auto, and Markers, Theirs, Yours and a tool settle them")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TwoWorkspaces two = MakeTwo(server);
	const String original = NumberedLines("base", 5);
	const char* names[] = {"Markers.txt", "Theirs.txt", "Yours.txt", "Tool.txt", "BadTool.txt"};

	for (const char* name : names)
	{
		WriteText(two.First, name, original.View());
	}

	AddPaths(two.First, {"Markers.txt", "Theirs.txt", "Yours.txt", "Tool.txt", "BadTool.txt"});
	Submit(two.First, "first");
	Sync(two.Second);
	Checkout(two.First, {"Markers.txt", "Theirs.txt", "Yours.txt", "Tool.txt", "BadTool.txt"});
	Checkout(two.Second, {"Markers.txt", "Theirs.txt", "Yours.txt", "Tool.txt", "BadTool.txt"});
	const String theirs = ReplaceLine(original.View(), 3, "theirs line 3");
	const String yours = ReplaceLine(original.View(), 3, "yours line 3");

	for (const char* name : names)
	{
		WriteText(two.First, name, theirs.View());
		WriteText(two.Second, name, yours.View());
	}

	Submit(two.First, "theirs");
	Sync(two.Second);

	const ResolveFilesResult automatic = Resolve(two.Second, EResolveMode::Auto);
	REQUIRE(automatic.Files.Size() == 5);

	for (const ResolvedFile& file : automatic.Files)
	{
		CHECK(file.Outcome == EResolveOutcome::Conflicts);
		CHECK(file.ConflictCount == 1);
	}

	CHECK(ReadText(two.Second, "Markers.txt").View() == yours.View());
	CHECK(GetOpened(two.Second, "Markers.txt").bNeedsResolve);

	const ResolveFilesResult markers = Resolve(two.Second, EResolveMode::Markers, {"Markers.txt"});
	REQUIRE(markers.Files.Size() == 1);
	CHECK(markers.Files[0].Outcome == EResolveOutcome::Resolved);
	CHECK(markers.Files[0].How == EResolveType::Markers);
	const String marked = ReadText(two.Second, "Markers.txt");
	CHECK(marked.Contains("<<<<<<< yours //Game/Main/Markers.txt (local, opened at 1)\nyours line 3\n"));
	CHECK(marked.Contains("||||||| base //Game/Main/Markers.txt@1\nbase line 3\n"));
	CHECK(marked.Contains("=======\ntheirs line 3\n>>>>>>> theirs //Game/Main/Markers.txt@2\n"));
	CHECK(marked.View().StartsWith("base line 1\nbase line 2\n<<<<<<<"));

	Resolve(two.Second, EResolveMode::Theirs, {"Theirs.txt"});
	CHECK(ReadText(two.Second, "Theirs.txt").View() == theirs.View());
	CHECK_FALSE(IsReadOnly(two.Second, "Theirs.txt"));
	Resolve(two.Second, EResolveMode::Yours, {"Yours.txt"});
	CHECK(ReadText(two.Second, "Yours.txt").View() == yours.View());

	const ResolveFilesResult tool = Resolve(two.Second, EResolveMode::Tool, {"Tool.txt"}, "sh -c \"cat {Yours} {Theirs} > {Out}\"");
	REQUIRE(tool.Files.Size() == 1);
	CHECK_MESSAGE(tool.Files[0].Outcome == EResolveOutcome::Resolved, ToTestText(tool.Files[0].Detail.View()));
	CHECK(ReadText(two.Second, "Tool.txt").View() == Format("{}{}", yours, theirs).View());

	const ResolveFilesResult bad_tool = Resolve(two.Second, EResolveMode::Tool, {"BadTool.txt"}, "false");
	REQUIRE(bad_tool.Files.Size() == 1);
	CHECK(bad_tool.Files[0].Outcome == EResolveOutcome::ToolFailed);
	CHECK(ReadText(two.Second, "BadTool.txt").View() == yours.View());
	Resolve(two.Second, EResolveMode::Yours, {"BadTool.txt"});

	const SubmitChangeResult submitted = Submit(two.Second, "settled");
	CHECK(submitted.Files.Size() == 4);
	REQUIRE(submitted.Unchanged.Size() == 1);
	CHECK(submitted.Unchanged[0].View() == "Theirs.txt");
	Sync(two.First);
	CHECK(ReadText(two.First, "Theirs.txt").View() == theirs.View());
	CHECK(ReadText(two.First, "Yours.txt").View() == yours.View());
}

TEST_CASE("A binary file changed on both sides is resolved with Theirs or Yours, never merged")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TwoWorkspaces two = MakeTwo(server);
	FileType shared_binary = FileType::Default(EFileTypeBase::Binary);
	shared_binary.Flags = EFileTypeFlags::None;
	WriteTestBytes(LocalPath(two.First, "Take.bin").View(), MakeNoiseBytes(3000, 1).ToByteView());
	WriteTestBytes(LocalPath(two.First, "Keep.bin").View(), MakeNoiseBytes(3000, 2).ToByteView());
	AddPaths(two.First, {"Take.bin", "Keep.bin"}, shared_binary);
	Submit(two.First, "first");
	Sync(two.Second);
	Checkout(two.First, {"Take.bin", "Keep.bin"});
	Checkout(two.Second, {"Take.bin", "Keep.bin"});
	const ByteBuffer theirs = MakeNoiseBytes(4000, 3);
	const ByteBuffer yours = MakeNoiseBytes(5000, 4);

	for (const char* name : {"Take.bin", "Keep.bin"})
	{
		WriteTestBytes(LocalPath(two.First, name).View(), theirs.ToByteView());
		WriteTestBytes(LocalPath(two.Second, name).View(), yours.ToByteView());
	}

	Submit(two.First, "theirs");
	Sync(two.Second);
	const ResolveFilesResult automatic = Resolve(two.Second, EResolveMode::Auto);
	REQUIRE(automatic.Files.Size() == 2);
	CHECK(automatic.Files[0].Outcome == EResolveOutcome::NeedsChoice);
	CHECK(automatic.Files[0].Detail.Contains("-Theirs"));

	Resolve(two.Second, EResolveMode::Theirs, {"Take.bin"});
	CHECK(HaveSameBytes(ReadTestBytes(LocalPath(two.Second, "Take.bin").View()), theirs));
	const ResolveFilesResult kept = Resolve(two.Second, EResolveMode::Yours, {"Keep.bin"});
	REQUIRE(kept.Files.Size() == 1);
	CHECK(kept.Files[0].How == EResolveType::Yours);
	CHECK(HaveSameBytes(ReadTestBytes(LocalPath(two.Second, "Keep.bin").View()), yours));

	Submit(two.Second, "settled");
	Sync(two.First);
	CHECK(HaveSameBytes(ReadTestBytes(LocalPath(two.First, "Keep.bin").View()), yours));
	CHECK(HaveSameBytes(ReadTestBytes(LocalPath(two.First, "Take.bin").View()), theirs));
}

TEST_CASE("An opened file deleted at head, and an add someone else beat, are reported and left alone")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TwoWorkspaces two = MakeTwo(server);
	WriteText(two.First, "Doomed.txt", "doomed\n");
	AddPaths(two.First, {"Doomed.txt"});
	Submit(two.First, "first");
	Sync(two.Second);

	Checkout(two.Second, {"Doomed.txt"});
	WriteText(two.Second, "Doomed.txt", "still mine\n");
	WriteText(two.Second, "Race.txt", "second's add\n");
	AddPaths(two.Second, {"Race.txt"});

	const Array<String> doomed = ToList({"Doomed.txt"});
	DeleteOptions delete_options;
	delete_options.Paths = Span<const String>(doomed.Data(), doomed.Size());
	delete_options.CurrentFolder = two.First.Local.GetRoot();
	REQUIRE(DeleteFiles(two.First.Local, two.First.Session, delete_options).has_value());
	WriteText(two.First, "Race.txt", "first's add\n");
	AddPaths(two.First, {"Race.txt"});
	Submit(two.First, "delete and add");

	const SyncFilesResult synced = Sync(two.Second);
	const SyncFileAction* deleted = FindSynced(synced, "Doomed.txt");
	REQUIRE(deleted != nullptr);
	CHECK(deleted->Opened == EOpenedSyncOutcome::DeletedAtTarget);
	const SyncFileAction* raced = FindSynced(synced, "Race.txt");
	REQUIRE(raced != nullptr);
	CHECK(raced->Opened == EOpenedSyncOutcome::AddedAtTarget);
	CHECK(ReadText(two.Second, "Doomed.txt").View() == "still mine\n");
	CHECK(ReadText(two.Second, "Race.txt").View() == "second's add\n");

	const ResolveFilesResult resolved = Resolve(two.Second, EResolveMode::Auto);
	const ResolvedFile* doomed_file = FindResolved(resolved, "Doomed.txt");
	REQUIRE(doomed_file != nullptr);
	CHECK(doomed_file->Outcome == EResolveOutcome::TheirsDeleted);
	CHECK(doomed_file->Detail.Contains("revert"));
	const ResolvedFile* race_file = FindResolved(resolved, "Race.txt");
	REQUIRE(race_file != nullptr);
	CHECK(race_file->Outcome == EResolveOutcome::AddedByOther);

	ClientResult<SubmitChangeResult> refused = TrySubmit(two.Second, "can't");
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().Message().Contains("Race.txt"));

	const Array<String> revert_doomed = ToList({"Doomed.txt"});
	RevertOptions revert_options;
	revert_options.Paths = Span<const String>(revert_doomed.Data(), revert_doomed.Size());
	revert_options.CurrentFolder = two.Second.Local.GetRoot();
	REQUIRE(RevertFiles(two.Second.Local, two.Second.Session, revert_options).has_value());
	CHECK_FALSE(FileExists(LocalPath(two.Second, "Doomed.txt").View()));
	const Result<Optional<HaveRow>> gone_have = two.Second.Local.GetHaveList().Find("Doomed.txt");
	REQUIRE(gone_have.has_value());
	CHECK_FALSE(gone_have->HasValue());
}

TEST_CASE("Sync clears an opened delete when the file was already deleted at head")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TwoWorkspaces two = MakeTwo(server);
	WriteText(two.First, "Source/Containers/Name.hpp", "struct Name {};\n");
	WriteText(two.First, "Keep.txt", "keep\n");
	AddPaths(two.First, {"Source/Containers/Name.hpp", "Keep.txt"});
	Submit(two.First, "initial");
	Sync(two.Second);

	const Array<String> name_paths = ToList({"Source/Containers/Name.hpp"});
	DeleteOptions delete_first;
	delete_first.Paths = Span<const String>(name_paths.Data(), name_paths.Size());
	delete_first.CurrentFolder = two.First.Local.GetRoot();
	REQUIRE(DeleteFiles(two.First.Local, two.First.Session, delete_first).has_value());

	DeleteOptions delete_second;
	delete_second.Paths = Span<const String>(name_paths.Data(), name_paths.Size());
	delete_second.CurrentFolder = two.Second.Local.GetRoot();
	REQUIRE(DeleteFiles(two.Second.Local, two.Second.Session, delete_second).has_value());

	Submit(two.First, "delete Name.hpp");

	const SyncFilesResult synced = Sync(two.Second);
	const SyncFileAction* deleted = FindSynced(synced, "Source/Containers/Name.hpp");
	REQUIRE(deleted != nullptr);
	CHECK(deleted->Action == ESyncAction::Delete);
	CHECK(deleted->Opened == EOpenedSyncOutcome::DeletedAtTarget);
	CHECK_FALSE(FileExists(LocalPath(two.Second, "Source/Containers/Name.hpp").View()));

	const Result<Optional<HaveRow>> have = two.Second.Local.GetHaveList().Find("Source/Containers/Name.hpp");
	REQUIRE(have.has_value());
	CHECK_FALSE(have->HasValue());

	const ClientResult<Array<OpenedRecord>> opened = ListOpenedFiles(two.Second.Local, two.Second.Session, {});
	REQUIRE(opened.has_value());
	CHECK(opened->IsEmpty());

	const SyncFilesResult again = Sync(two.Second);
	CHECK(again.Files.IsEmpty());
}

TEST_CASE("Diff writes a modified text file as diff -u does, and binary files as sizes and ids")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "work", server.Sub("Work").View());
	const String original = NumberedLines("text", 30);
	WriteText(workspace, "Text.txt", original.View());
	WriteTestBytes(LocalPath(workspace, "Data.bin").View(), MakeNoiseBytes(2000, 7).ToByteView());
	AddPaths(workspace, {"Text.txt", "Data.bin"});
	Submit(workspace, "first");

	Checkout(workspace, {"Text.txt", "Data.bin"});
	String changed = ReplaceLine(original.View(), 3, "changed 3");
	changed = ReplaceLine(changed.View(), 20, "changed 20\nadded after 20");
	WriteText(workspace, "Text.txt", changed.View());
	WriteTestBytes(LocalPath(workspace, "Data.bin").View(), MakeNoiseBytes(2100, 8).ToByteView());

	String output;
	DiffOptions options;
	const Array<String> text_only = ToList({"Text.txt"});
	options.Paths = Span<const String>(text_only.Data(), text_only.Size());
	options.CurrentFolder = workspace.Local.GetRoot();
	ClientResult<DiffFilesResult> diffed = DiffFiles(workspace.Local, workspace.Session, options, [&](StringView text) -> Result<> {
		output.Append(text);

		return {};
	});
	REQUIRE(diffed.has_value());
	REQUIRE(diffed->Files.Size() == 1);
	CHECK(diffed->Files[0].bDiffers);
	CHECK(diffed->Files[0].BaseLabel.View() == "//Game/Main/Text.txt@1");
	CHECK(output.View().StartsWith("--- //Game/Main/Text.txt@1\n+++ "));

	const String base_file = server.Sub("Base.txt");
	WriteTestText(base_file.View(), original.View());
	Array<String> args;
	args.PushBack(String("-u"));
	args.PushBack(base_file);
	args.PushBack(LocalPath(workspace, "Text.txt"));
	Result<ChildProcess> diff_tool = ChildProcess::Start("diff", Span<const String>(args.Data(), args.Size()));
	REQUIRE(diff_tool.has_value());
	String expected;
	String line;
	uint32 count = 0;

	while (diff_tool->ReadLine(line))
	{
		if (++count > 2)
		{
			expected.Append(line.View());
			expected.Append("\n");
		}
	}

	(void)diff_tool->Wait();
	const size_t hunks = output.View().Find("@@");
	REQUIRE(hunks != kInvalidIndex);
	CHECK(ToTestText(output.View().Substring(hunks)) == ToTestText(expected.View()));

	String all;
	DiffOptions every;
	every.CurrentFolder = workspace.Local.GetRoot();
	ClientResult<DiffFilesResult> both = DiffFiles(workspace.Local, workspace.Session, every, [&](StringView text) -> Result<> {
		all.Append(text);

		return {};
	});
	REQUIRE(both.has_value());
	CHECK(both->Files.Size() == 2);
	CHECK(all.Contains("Binary files //Game/Main/Data.bin@1 (2000 bytes, "));
	CHECK(all.Contains("(2100 bytes, "));
	CHECK(all.Contains(") differ\n"));

	Submit(workspace, "second");
	String revisions;
	DiffOptions between;
	const Array<String> at_first = ToList({"Text.txt@1"});
	between.Paths = Span<const String>(at_first.Data(), at_first.Size());
	between.CurrentFolder = workspace.Local.GetRoot();
	between.Against = "#head";
	ClientResult<DiffFilesResult> history = DiffFiles(workspace.Local, workspace.Session, between, [&](StringView text) -> Result<> {
		revisions.Append(text);

		return {};
	});
	REQUIRE(history.has_value());
	CHECK(revisions.View().StartsWith("--- //Game/Main/Text.txt@1\n+++ //Game/Main/Text.txt@2\n"));
	CHECK(revisions.View().Substring(revisions.View().Find("@@")) == output.View().Substring(hunks));
}

TEST_CASE("A numbered pending change submits with its own description, and a key from the old layout resumes")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "work", server.Sub("Work").View());
	WriteText(workspace, "A.txt", "a\n");
	WriteText(workspace, "B.txt", "b\n");
	AddPaths(workspace, {"A.txt", "B.txt"});
	Submit(workspace, "first");

	ClientResult<PendingChangeRecord> pending = CreatePendingChange(workspace.Session, "numbered change");
	REQUIRE(pending.has_value());
	const Array<String> a_only = ToList({"A.txt"});
	CheckoutOptions checkout;
	checkout.Paths = Span<const String>(a_only.Data(), a_only.Size());
	checkout.CurrentFolder = workspace.Local.GetRoot();
	checkout.Change = pending->Change;
	REQUIRE(CheckoutFiles(workspace.Local, workspace.Session, checkout).has_value());
	Checkout(workspace, {"B.txt"});
	WriteText(workspace, "A.txt", "a2\n");
	WriteText(workspace, "B.txt", "b2\n");

	const UUID old_key;
	WriteTestText(JoinPath(workspace.Local.GetStateFolder().View(), kSubmitKeyFileName).View(), Format("{}\n", old_key.ToString()).View());
	SubmitOptions numbered;
	numbered.Change = pending->Change;
	ClientResult<SubmitChangeResult> refused = SubmitChange(workspace.Local, workspace.Session, numbered);
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().Message().Contains("-Change default"));

	const SubmitChangeResult resumed = Submit(workspace, "default change");
	CHECK(resumed.bResumed);
	CHECK(resumed.SubmitKey == old_key);
	REQUIRE(resumed.Files.Size() == 1);
	CHECK(resumed.Files[0].StreamPath.View() == "B.txt");
	CHECK_FALSE(FileExists(JoinPath(workspace.Local.GetStateFolder().View(), kSubmitKeyFileName).View()));

	ClientResult<SubmitChangeResult> submitted = SubmitChange(workspace.Local, workspace.Session, numbered);

	if (!submitted)
	{
		FAIL(ToTestText(submitted.error().Message()));
	}

	CHECK_FALSE(submitted->bResumed);
	CHECK(submitted->PendingChange == pending->Change);
	REQUIRE(submitted->Files.Size() == 1);
	CHECK(submitted->Files[0].StreamPath.View() == "A.txt");
	CHECK(CountOpened(workspace) == 0);
	const Result<Optional<UUID>> cleared = LoadSubmitKey(workspace.Local);
	REQUIRE(cleared.has_value());
	CHECK_FALSE(cleared->HasValue());
	ClientResult<Array<PendingChangeRecord>> left = ListPendingChanges(workspace.Session);
	REQUIRE(left.has_value());
	CHECK(left->IsEmpty());
}

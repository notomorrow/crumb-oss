// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "ClientTestSupport.hpp"
#include <Core/Containers/HashMap.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/PrintFile.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

#include <chrono>

using namespace CR;

namespace {





struct TreeFile
{
	String Path;
	ByteBuffer Bytes;
	bool bText = true;
};

ByteBuffer TextBuffer(StringView text)
{
	return ByteBuffer(ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()));
}



Array<TreeFile> WriteMixedTree(StringView root)
{
	Array<TreeFile> files;

	for (uint32 index = 0; index < 300; ++index)
	{
		TreeFile& file = files.EmplaceBack();
		file.Path = index % 25 == 0 ? Format("Source/Ünïcode/日本語{}.txt", index) : Format("Source/Module{}/Part{}/File{}.txt", index % 10, index % 3, index);
		const StringView ending = index % 7 == 0 ? StringView("\r\n") : StringView("\n");
		String text;

		for (uint32 line = 0; line <= index % 20; ++line)
		{
			text.Append(Format("Line {} of file {}{}", line, index, ending).View());
		}

		file.Bytes = TextBuffer(text.View());
	}

	files.PushBack(TreeFile{String("Empty.txt"), ByteBuffer(), true});
	files.PushBack(TreeFile{String("Content/Small.bin"), MakeNoiseBytes(100 * kKiB, 1), false});
	files.PushBack(TreeFile{String("Content/Medium.bin"), MakeNoiseBytes(5 * kMiB, 2), false});
	files.PushBack(TreeFile{String("Content/Large.bin"), MakeNoiseBytes(40 * kMiB, 3), false});

	for (const TreeFile& file : files)
	{
		WriteTestBytes(JoinPath(root, file.Path.View()).View(), file.Bytes.ToByteView());
	}

	return files;
}


ByteBuffer ExpectedSyncedBytes(const TreeFile& file)
{
	if (!file.bText)
	{
		return ByteBuffer(file.Bytes.ToByteView());
	}

	const String normalized = NormalizeLineEndings(StringView(reinterpret_cast<const char*>(file.Bytes.Data()), file.Bytes.Size()));

	return TextBuffer(normalized.View());
}

ClientResult<AddFilesResult> AddAll(TestWorkspace& workspace)
{
	const String everything[] = {String(".")};
	AddFilesOptions options;
	options.Paths = Span<const String>(everything, 1);
	options.CurrentFolder = workspace.Local.GetRoot();

	return AddFiles(workspace.Local, workspace.Session, options);
}

ClientResult<AddFilesResult> AddPaths(TestWorkspace& workspace, std::initializer_list<const char*> paths)
{
	Array<String> list;

	for (const char* path : paths)
	{
		list.PushBack(String(path));
	}

	AddFilesOptions options;
	options.Paths = Span<const String>(list.Data(), list.Size());
	options.CurrentFolder = workspace.Local.GetRoot();

	return AddFiles(workspace.Local, workspace.Session, options);
}

ClientResult<SubmitChangeResult> Submit(TestWorkspace& workspace, StringView description)
{
	SubmitOptions options;
	options.Description = description;

	return SubmitChange(workspace.Local, workspace.Session, options);
}

ClientResult<SyncFilesResult> Sync(TestWorkspace& workspace, Optional<ChangeId> target = {}, bool force = false, bool preview = false, bool allow_mass_delete = false)
{
	SyncOptions options;
	options.Target = target;
	options.bForce = force;
	options.bPreview = preview;
	options.bAllowMassDelete = allow_mass_delete;

	return SyncFiles(workspace.Local, workspace.Session, nullptr, options);
}

uint64 CountHaveRows(TestWorkspace& workspace)
{
	const Result<uint64> count = workspace.Local.GetHaveList().Count();
	REQUIRE(count.has_value());

	return *count;
}

size_t CountOpened(TestWorkspace& workspace)
{
	const Result<Array<OpenedRow>> opened = workspace.Local.GetHaveList().GetOpened();
	REQUIRE(opened.has_value());

	return opened->Size();
}

String LocalPath(TestWorkspace& workspace, StringView stream_path)
{
	return JoinPath(workspace.Local.GetRoot(), stream_path);
}

bool IsReadOnly(TestWorkspace& workspace, StringView stream_path)
{
	const Result<bool> read_only = IsFileReadOnly(LocalPath(workspace, stream_path).View());

	return read_only.has_value() && *read_only;
}

size_t CountActions(const SyncFilesResult& result, ESyncAction action)
{
	size_t count = 0;

	for (const SyncFileAction& file : result.Files)
	{
		count += file.Action == action ? 1 : 0;
	}

	return count;
}

float64 SecondsSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<float64>(std::chrono::steady_clock::now() - start).count();
}

float64 MiBPerSecond(uint64 bytes, float64 seconds)
{
	return seconds <= 0 ? 0 : static_cast<float64>(bytes) / static_cast<float64>(kMiB) / seconds;
}

} // namespace

TEST_CASE("A mixed tree added and submitted in one workspace syncs into another with the same bytes")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	const Array<TreeFile> tree = WriteMixedTree(first.Local.GetRoot());
	WriteTestText(LocalPath(first, "Refused@Name.txt").View(), "a name the depot refuses\n");

	ClientResult<AddFilesResult> added = AddAll(first);
	REQUIRE(added.has_value());
	CHECK(added->Added.Size() == tree.Size());
	REQUIRE(added->Skipped.Size() == 1);
	CHECK(added->Skipped[0].Path.View() == "Refused@Name.txt");
	CHECK(CountOpened(first) == tree.Size());

	const auto submit_start = std::chrono::steady_clock::now();
	ClientResult<SubmitChangeResult> submitted = Submit(first, "The first change\nwith a second line");
	const float64 submit_seconds = SecondsSince(submit_start);

	if (!submitted)
	{
		FAIL(ToTestText(submitted.error().Message()));
	}

	CHECK(submitted->Change == ChangeId(1));
	CHECK(submitted->Files.Size() == tree.Size());
	CHECK_FALSE(submitted->bResumed);
	CHECK(submitted->Upload.ChunksSent == submitted->MissingChunks);
	CHECK(submitted->Upload.Requests < 20);
	CHECK(CountOpened(first) == 0);
	CHECK(CountHaveRows(first) == tree.Size());
	CHECK(IsReadOnly(first, "Content/Large.bin"));
	CHECK(IsReadOnly(first, "Source/Module1/Part1/File1.txt"));

	const Result<Optional<UUID>> key_after = LoadSubmitKey(first.Local);
	REQUIRE(key_after.has_value());
	CHECK_FALSE(key_after->HasValue());

	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	const auto sync_start = std::chrono::steady_clock::now();
	ClientResult<SyncFilesResult> synced = Sync(second);
	const float64 sync_seconds = SecondsSince(sync_start);

	if (!synced)
	{
		FAIL(ToTestText(synced.error().Message()));
	}

	CHECK(synced->Target == ChangeId(1));
	CHECK(synced->bMovedBaseChange);
	CHECK(CountActions(*synced, ESyncAction::Add) == tree.Size());
	CHECK(synced->Download.FilesPlaced == tree.Size());
	CHECK(synced->Download.Requests < 20);

	uint64 total_bytes = 0;

	for (const TreeFile& file : tree)
	{
		const ByteBuffer on_disk = ReadTestBytes(LocalPath(second, file.Path.View()).View());
		const bool same = HaveSameBytes(on_disk, ExpectedSyncedBytes(file));
		CHECK_MESSAGE(same, ToTestText(file.Path.View()));
		CHECK_MESSAGE(IsReadOnly(second, file.Path.View()), ToTestText(file.Path.View()));
		total_bytes += file.Bytes.Size();

		const Result<Optional<HaveRow>> first_row = first.Local.GetHaveList().Find(file.Path.View());
		const Result<Optional<HaveRow>> second_row = second.Local.GetHaveList().Find(file.Path.View());
		REQUIRE(first_row.has_value());
		REQUIRE(second_row.has_value());
		REQUIRE(first_row->HasValue());
		REQUIRE(second_row->HasValue());
		CHECK((*first_row)->ContentId == (*second_row)->ContentId);
		CHECK((*second_row)->Change == ChangeId(1));
		CHECK((*second_row)->Size == on_disk.Size());
	}

	CHECK(CountHaveRows(second) == tree.Size());
	const Result<ChangeId> base = second.Local.GetHaveList().GetBaseChange();
	REQUIRE(base.has_value());
	CHECK(*base == ChangeId(1));

	ClientResult<SyncFilesResult> again = Sync(second);
	REQUIRE(again.has_value());
	CHECK(again->Files.IsEmpty());
	CHECK(again->Download.ChunksFetched == 0);

	ClientResult<WorkspaceScan> status = GetStatus(second.Local, &second.Session, {});
	REQUIRE(status.has_value());
	CHECK(status->Files.IsEmpty());

	ByteBuffer printed;
	ClientResult<PrintedFile> print = PrintFile(&second.Local, second.Session, "Content/Medium.bin@1", second.Local.GetRoot(), nullptr, [&](ConstByteView bytes) -> Result<> {
		printed.InsertRaw(bytes.Data(), bytes.Size());

		return {};
	});
	REQUIRE(print.has_value());
	CHECK(HaveSameBytes(printed, tree[302].Bytes));

	printed = ByteBuffer();
	print = PrintFile(nullptr, second.Session, "//Game/Main/Source/Module7/Part1/File7.txt#head", StringView(), nullptr, [&](ConstByteView bytes) -> Result<> {
		printed.InsertRaw(bytes.Data(), bytes.Size());

		return {};
	});

	if (!print)
	{
		FAIL(ToTestText(print.error().Message()));
	}

	CHECK(HaveSameBytes(printed, ExpectedSyncedBytes(tree[7])));

	ClientResult<Array<ChangeRecord>> log = GetLog(second.Local, second.Session, {});
	REQUIRE(log.has_value());
	REQUIRE(log->Size() == 1);
	CHECK((*log)[0].Change == ChangeId(1));
	CHECK((*log)[0].WorkspaceName.View() == "first");
	CHECK((*log)[0].Description.View().StartsWith("The first change"));

	ClientResult<ChangeDescription> described = DescribeChange(second.Session, ChangeId(1));
	REQUIRE(described.has_value());
	CHECK(described->Change.Change == ChangeId(1));
	CHECK(described->Files.Size() == tree.Size());

	ClientResult<StreamFiles> listed = ListStreamFiles(second.Local, second.Session, {});
	REQUIRE(listed.has_value());
	CHECK(listed->Change == ChangeId(1));
	CHECK(listed->Files.Size() == tree.Size());

	const String pattern("Content/...");
	StreamFilesOptions content_only;
	content_only.Paths = Span<const String>(&pattern, 1);
	ClientResult<StreamFiles> content = ListStreamFiles(second.Local, second.Session, content_only);
	REQUIRE(content.has_value());
	CHECK(!content->Files.IsEmpty());
	CHECK(content->Files.Size() < tree.Size());

	for (const FileRecord& file : content->Files)
	{
		CHECK(file.StreamPath.View().StartsWith("Content/"));
	}

	MESSAGE(ToTestText(Format(
						   "Throughput on loopback: submit of {} files, {} MiB, in {:.2f} s ({:.0f} MiB/s, {} chunks in {} requests); sync in {:.2f} s ({:.0f} MiB/s, {} requests over {} connections)",
						   tree.Size(),
						   total_bytes / kMiB,
						   submit_seconds,
						   MiBPerSecond(total_bytes, submit_seconds),
						   submitted->Upload.ChunksSent,
						   submitted->Upload.Requests,
						   sync_seconds,
						   MiBPerSecond(total_bytes, sync_seconds),
						   synced->Download.Requests,
						   synced->Download.Connections)
	                       .View()));
}

TEST_CASE("Files added later arrive with sync, and syncing back to the first change removes them")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	WriteTestText(LocalPath(first, "A.txt").View(), "a\n");
	WriteTestText(LocalPath(first, "Folder/B.txt").View(), "b\n");
	REQUIRE(AddAll(first).has_value());
	REQUIRE(Submit(first, "one").has_value());

	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	REQUIRE(Sync(second).has_value());
	CHECK(CountHaveRows(second) == 2);

	WriteTestText(LocalPath(first, "Folder/C.txt").View(), "c\n");
	WriteTestBytes(LocalPath(first, "Deep/Er/D.bin").View(), MakeNoiseBytes(300 * kKiB, 9).ToByteView());
	ClientResult<AddFilesResult> more = AddPaths(first, {"Folder", "Deep"});
	REQUIRE(more.has_value());
	CHECK(more->Added.Size() == 2);
	ClientResult<SubmitChangeResult> two = Submit(first, "two");
	REQUIRE(two.has_value());
	CHECK(two->Change == ChangeId(2));

	ClientResult<SyncFilesResult> to_head = Sync(second);
	REQUIRE(to_head.has_value());
	CHECK(to_head->Target == ChangeId(2));
	CHECK(CountActions(*to_head, ESyncAction::Add) == 2);
	CHECK(CountHaveRows(second) == 4);
	CHECK(FileExists(LocalPath(second, "Deep/Er/D.bin").View()));

	ClientResult<SyncFilesResult> back = Sync(second, ChangeId(1));
	REQUIRE(back.has_value());
	CHECK(back->Target == ChangeId(1));
	CHECK(CountActions(*back, ESyncAction::Delete) == 2);
	CHECK_FALSE(FileExists(LocalPath(second, "Folder/C.txt").View()));
	CHECK_FALSE(FileExists(LocalPath(second, "Deep/Er/D.bin").View()));
	CHECK_FALSE(FolderExists(LocalPath(second, "Deep").View()));
	CHECK(FileExists(LocalPath(second, "Folder/B.txt").View()));
	CHECK(CountHaveRows(second) == 2);
	const Result<ChangeId> base_back = second.Local.GetHaveList().GetBaseChange();
	REQUIRE(base_back.has_value());
	CHECK(*base_back == ChangeId(1));

	ClientResult<SyncFilesResult> forward = Sync(second);
	REQUIRE(forward.has_value());
	CHECK(CountActions(*forward, ESyncAction::Add) == 2);
	CHECK(forward->Download.ChunksFromCache > 0);
	CHECK(CountHaveRows(second) == 4);
	CHECK(ReadTestBytes(LocalPath(second, "Folder/C.txt").View()).Size() == 2);

	ClientResult<SyncFilesResult> own = Sync(first);
	REQUIRE(own.has_value());
	CHECK(own->Download.ChunksFetched == 0);
	CHECK(CountActions(*own, ESyncAction::Add) == 0);

	// After a full sync to change 2, submitting change 3 leaves BaseChange at 2 while the submitted file is at 3.
	// Syncing back to @2 (same as BaseChange) must still roll back the submitted file.
	WriteTestText(LocalPath(first, "Extra.txt").View(), "v3\n");
	REQUIRE(AddPaths(first, {"Extra.txt"}).has_value());
	ClientResult<SubmitChangeResult> three = Submit(first, "three");
	REQUIRE(three.has_value());
	CHECK(three->Change == ChangeId(3));

	const Result<Optional<HaveRow>> extra_have = first.Local.GetHaveList().Find("Extra.txt");
	REQUIRE(extra_have.has_value());
	REQUIRE(extra_have->HasValue());
	CHECK((*extra_have)->bOffBase);

	ClientResult<SyncFilesResult> back_to_base = Sync(first, ChangeId(2));
	REQUIRE(back_to_base.has_value());
	CHECK(CountActions(*back_to_base, ESyncAction::Delete) == 1);
	CHECK_FALSE(FileExists(LocalPath(first, "Extra.txt").View()));
}

TEST_CASE("A submit stopped after its upload resumes with the same key and uploads no chunk again")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "work", server.Sub("Work").View());
	WriteTestBytes(LocalPath(workspace, "Big.bin").View(), MakeNoiseBytes(6 * kMiB, 4).ToByteView());

	for (uint32 index = 0; index < 20; ++index)
	{
		WriteTestText(LocalPath(workspace, Format("Small/File{}.txt", index).View()).View(), Format("small {}\n", index).View());
	}

	REQUIRE(AddAll(workspace).has_value());

	SubmitOptions stopped;
	stopped.Description = "interrupted";
	stopped.OnStage = [](ESubmitStage stage, const SubmitChangeResult&) -> ClientResult<> {
		if (stage == ESubmitStage::Uploaded)
		{
			return RemoteError(Error(String("the test stops the submit here")));
		}

		return {};
	};
	ClientResult<SubmitChangeResult> first_try = SubmitChange(workspace.Local, workspace.Session, stopped);
	REQUIRE_FALSE(first_try.has_value());

	const Result<Optional<UUID>> kept = LoadSubmitKey(workspace.Local);
	REQUIRE(kept.has_value());
	REQUIRE(kept->HasValue());
	CHECK(CountOpened(workspace) == 21);
	CHECK(CountHaveRows(workspace) == 0);

	ClientResult<SubmitChangeResult> resumed = Submit(workspace, "interrupted");

	if (!resumed)
	{
		FAIL(ToTestText(resumed.error().Message()));
	}

	CHECK(resumed->bResumed);
	CHECK(resumed->SubmitKey == **kept);
	CHECK(resumed->MissingChunks == 0);
	CHECK(resumed->Upload.ChunksSent == 0);
	CHECK(resumed->Change == ChangeId(1));
	CHECK(CountOpened(workspace) == 0);
	CHECK(CountHaveRows(workspace) == 21);

	WriteTestText(LocalPath(workspace, "Later.txt").View(), "later\n");
	REQUIRE(AddPaths(workspace, {"Later.txt"}).has_value());
	SubmitOptions after_commit;
	after_commit.Description = "committed but not finished";
	after_commit.OnStage = [](ESubmitStage stage, const SubmitChangeResult&) -> ClientResult<> {
		if (stage == ESubmitStage::Committed)
		{
			return RemoteError(Error(String("the test stops the submit after the commit")));
		}

		return {};
	};
	REQUIRE_FALSE(SubmitChange(workspace.Local, workspace.Session, after_commit).has_value());
	CHECK(CountOpened(workspace) == 1);

	ClientResult<SubmitChangeResult> finished = Submit(workspace, "committed but not finished");
	REQUIRE(finished.has_value());
	CHECK(finished->bResumed);
	CHECK(finished->bAlreadyCommitted);
	CHECK(finished->Change == ChangeId(2));
	CHECK(finished->Upload.ChunksSent == 0);
	CHECK(CountOpened(workspace) == 0);
	CHECK(CountHaveRows(workspace) == 22);

	ClientResult<Array<ChangeRecord>> log = GetLog(workspace.Local, workspace.Session, {});
	REQUIRE(log.has_value());
	CHECK(log->Size() == 2);
}

TEST_CASE("A second workspace adding a path another submitted first is refused and keeps its state")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	WriteTestText(LocalPath(first, "Shared.txt").View(), "from the first\n");
	WriteTestText(LocalPath(second, "Shared.txt").View(), "from the second\n");
	REQUIRE(AddPaths(first, {"Shared.txt"}).has_value());
	REQUIRE(AddPaths(second, {"Shared.txt"}).has_value());
	REQUIRE(Submit(first, "first wins").has_value());

	ClientResult<SubmitChangeResult> refused = Submit(second, "second loses");
	REQUIRE_FALSE(refused.has_value());
	CHECK_MESSAGE(refused.error().Code() == EErrorCode::AlreadyExists, ToTestText(refused.error().Message()));
	CHECK(refused.error().Message().Contains("Shared.txt now exists at head"));
	CHECK(refused.error().Message().Contains("revert the add, sync"));
	REQUIRE(refused.error().Paths().Size() == 1);
	CHECK(refused.error().Paths()[0].View() == "Shared.txt");
	CHECK(CountOpened(second) == 1);
	CHECK(CountHaveRows(second) == 0);
	const Result<Optional<UUID>> key = LoadSubmitKey(second.Local);
	REQUIRE(key.has_value());
	CHECK_FALSE(key->HasValue());
	CHECK(ReadTestBytes(LocalPath(second, "Shared.txt").View()).Size() == 16);
	CHECK_FALSE(IsReadOnly(second, "Shared.txt"));

	TestWorkspace third = CreateTestWorkspace(server, "third", server.Sub("Third").View());
	WriteTestText(LocalPath(third, "Shared.txt").View(), "from the third\n");
	ClientResult<AddFilesResult> late = AddPaths(third, {"Shared.txt"});
	REQUIRE_FALSE(late.has_value());
	CHECK(late.error().Code() == EErrorCode::AlreadyExists);
	CHECK(CountOpened(third) == 0);
}

TEST_CASE("A hijacked file or an untracked file in the way stops sync until it is forced")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	WriteTestText(LocalPath(first, "A.txt").View(), "a\n");
	REQUIRE(AddAll(first).has_value());
	REQUIRE(Submit(first, "one").has_value());
	WriteTestText(LocalPath(first, "C.txt").View(), "c\n");
	REQUIRE(AddPaths(first, {"C.txt"}).has_value());
	REQUIRE(Submit(first, "two").has_value());

	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	REQUIRE(Sync(second).has_value());
	REQUIRE(SetFileReadOnly(LocalPath(second, "C.txt").View(), false).has_value());
	WriteTestText(LocalPath(second, "C.txt").View(), "edited without checkout\n");

	ClientResult<WorkspaceScan> status = GetStatus(second.Local, nullptr, {});
	REQUIRE(status.has_value());
	REQUIRE(status->Files.Size() == 1);
	CHECK(status->Files[0].State == EWorkspaceFileState::Hijacked);

	ClientResult<SyncFilesResult> preview = Sync(second, ChangeId(1), false, true);
	REQUIRE(preview.has_value());
	CHECK(CountActions(*preview, ESyncAction::Blocked) == 1);

	ClientResult<SyncFilesResult> blocked = Sync(second, ChangeId(1));
	REQUIRE_FALSE(blocked.has_value());
	CHECK(blocked.error().Message().Contains("C.txt"));
	CHECK(FileExists(LocalPath(second, "C.txt").View()));
	CHECK(CountHaveRows(second) == 2);

	ClientResult<SyncFilesResult> forced = Sync(second, ChangeId(1), true);
	REQUIRE(forced.has_value());
	CHECK(CountActions(*forced, ESyncAction::Delete) == 1);
	CHECK_FALSE(FileExists(LocalPath(second, "C.txt").View()));

	REQUIRE(Sync(second).has_value());
	WriteTestText(LocalPath(second, "D.txt").View(), "local and untracked\n");
	WriteTestText(LocalPath(first, "D.txt").View(), "from the depot\n");
	REQUIRE(AddPaths(first, {"D.txt"}).has_value());
	REQUIRE(Submit(first, "three").has_value());

	ClientResult<SyncFilesResult> in_the_way = Sync(second);
	REQUIRE_FALSE(in_the_way.has_value());
	CHECK(ReadTestBytes(LocalPath(second, "D.txt").View()).Size() == 20);

	ClientResult<SyncFilesResult> replaced = Sync(second, {}, true);
	REQUIRE(replaced.has_value());
	CHECK(ReadTestBytes(LocalPath(second, "D.txt").View()).Size() == 15);
	CHECK(IsReadOnly(second, "D.txt"));
}

TEST_CASE("A sync that would delete a quarter or more of the workspace stops, changing nothing, until it is allowed")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	constexpr uint32 kKeptCount = 4;
	constexpr uint32 kLaterCount = 30;
	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());

	for (uint32 index = 0; index < kKeptCount; ++index)
	{
		WriteTestText(LocalPath(first, Format("Kept/File{}.txt", index).View()).View(), Format("kept {}\n", index).View());
	}

	REQUIRE(AddAll(first).has_value());
	REQUIRE(Submit(first, "kept").has_value());

	for (uint32 index = 0; index < kLaterCount; ++index)
	{
		WriteTestText(LocalPath(first, Format("Later/File{}.txt", index).View()).View(), Format("later {}\n", index).View());
	}

	REQUIRE(AddPaths(first, {"Later"}).has_value());
	REQUIRE(Submit(first, "later").has_value());

	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	REQUIRE(Sync(second).has_value());
	CHECK(CountHaveRows(second) == kKeptCount + kLaterCount);

	ClientResult<SyncFilesResult> preview = Sync(second, ChangeId(1), false, true);
	REQUIRE(preview.has_value());
	CHECK(CountActions(*preview, ESyncAction::Delete) == kLaterCount);

	ClientResult<SyncFilesResult> stopped = Sync(second, ChangeId(1));
	REQUIRE_FALSE(stopped.has_value());
	CHECK(stopped.error().Message().Contains("delete 30 of the 34 files"));
	CHECK(stopped.error().Message().Contains("Later/File0.txt"));
	CHECK(stopped.error().Message().Contains("-AllowMassDelete"));
	CHECK(FileExists(LocalPath(second, "Later/File0.txt").View()));
	CHECK(CountHaveRows(second) == kKeptCount + kLaterCount);
	const Result<ChangeId> base_stopped = second.Local.GetHaveList().GetBaseChange();
	REQUIRE(base_stopped.has_value());
	CHECK(*base_stopped == ChangeId(2));

	ClientResult<SyncFilesResult> forced = Sync(second, ChangeId(1), true);
	REQUIRE_FALSE(forced.has_value());
	CHECK(FileExists(LocalPath(second, "Later/File0.txt").View()));

	ClientResult<SyncFilesResult> allowed = Sync(second, ChangeId(1), false, false, true);
	REQUIRE(allowed.has_value());
	CHECK(CountActions(*allowed, ESyncAction::Delete) == kLaterCount);
	CHECK_FALSE(FileExists(LocalPath(second, "Later/File0.txt").View()));
	CHECK(FileExists(LocalPath(second, "Kept/File0.txt").View()));
	CHECK(CountHaveRows(second) == kKeptCount);

	ClientResult<SyncFilesResult> forward = Sync(second);
	REQUIRE(forward.has_value());
	CHECK(CountActions(*forward, ESyncAction::Add) == kLaterCount);
}

TEST_CASE("Reverting an added file closes it on the server and keeps its bytes")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "work", server.Sub("Work").View());
	WriteTestText(LocalPath(workspace, "Keep.txt").View(), "keep me\n");
	REQUIRE(AddPaths(workspace, {"Keep.txt"}).has_value());
	CHECK(CountOpened(workspace) == 1);

	const String paths[] = {String("Keep.txt")};
	ClientResult<Array<RevertedFile>> reverted = RevertFiles(workspace.Local, workspace.Session, Span<const String>(paths, 1), workspace.Local.GetRoot());
	REQUIRE(reverted.has_value());
	REQUIRE(reverted->Size() == 1);
	CHECK((*reverted)[0].Action == EFileAction::Add);
	CHECK(CountOpened(workspace) == 0);
	CHECK(FileExists(LocalPath(workspace, "Keep.txt").View()));

	ClientResult<WorkspaceScan> status = GetStatus(workspace.Local, &workspace.Session, {});
	REQUIRE(status.has_value());
	REQUIRE(status->Files.Size() == 1);
	CHECK(status->Files[0].State == EWorkspaceFileState::Untracked);

	ClientResult<SubmitChangeResult> nothing = Submit(workspace, "nothing");
	CHECK_FALSE(nothing.has_value());
}

TEST_CASE("A submit whose connection dies during upload is finished by running it again on a new connection")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "work", server.Sub("Work").View());
	WriteTestBytes(LocalPath(workspace, "Big.bin").View(), MakeNoiseBytes(9 * kMiB, 6).ToByteView());
	REQUIRE(AddAll(workspace).has_value());

	SubmitOptions killed;
	killed.Description = "connection lost";
	killed.Transfer.MaxConnections = 1;
	killed.OnStage = [&workspace](ESubmitStage stage, const SubmitChangeResult&) -> ClientResult<> {
		if (stage == ESubmitStage::Begun)
		{
			workspace.Session.Close();
		}

		return {};
	};
	ClientResult<SubmitChangeResult> lost = SubmitChange(workspace.Local, workspace.Session, killed);
	REQUIRE_FALSE(lost.has_value());
	CHECK_FALSE(lost.error().IsFromServer());

	const Result<Optional<UUID>> kept = LoadSubmitKey(workspace.Local);
	REQUIRE(kept.has_value());
	REQUIRE(kept->HasValue());

	ClientResult<Connection> reconnected = server.Connect("work");
	REQUIRE(reconnected.has_value());
	workspace.Session = std::move(*reconnected);
	ClientResult<SubmitChangeResult> finished = Submit(workspace, "connection lost");
	REQUIRE(finished.has_value());
	CHECK(finished->bResumed);
	CHECK(finished->SubmitKey == **kept);
	CHECK(finished->Upload.ChunksSent == finished->MissingChunks);
	CHECK(finished->Change == ChangeId(1));
}

TEST_CASE("Many small files go to the server and back in a few requests")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	constexpr uint32 kFileCount = 2000;
	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());

	for (uint32 index = 0; index < kFileCount; ++index)
	{
		WriteTestText(LocalPath(first, Format("Many/Folder{}/File{}.txt", index % 40, index).View()).View(), Format("file {} says hello\n", index).View());
	}

	const auto add_start = std::chrono::steady_clock::now();
	ClientResult<AddFilesResult> added = AddAll(first);
	const float64 add_seconds = SecondsSince(add_start);
	REQUIRE(added.has_value());
	CHECK(added->Added.Size() == kFileCount);

	const auto submit_start = std::chrono::steady_clock::now();
	ClientResult<SubmitChangeResult> submitted = Submit(first, "many");
	const float64 submit_seconds = SecondsSince(submit_start);
	REQUIRE(submitted.has_value());
	CHECK(submitted->Upload.ChunksSent == kFileCount);
	CHECK(submitted->Upload.Requests <= 8);

	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	const auto sync_start = std::chrono::steady_clock::now();
	ClientResult<SyncFilesResult> synced = Sync(second);
	const float64 sync_seconds = SecondsSince(sync_start);
	REQUIRE(synced.has_value());
	CHECK(synced->Download.FilesPlaced == kFileCount);
	CHECK(synced->Download.Requests <= 16);
	CHECK(CountHaveRows(second) == kFileCount);

	MESSAGE(ToTestText(Format(
						   "{} small files: add {:.2f} s ({:.0f} files/s), submit {:.2f} s ({:.0f} files/s, {} requests), sync {:.2f} s ({:.0f} files/s, {} requests)",
						   kFileCount,
						   add_seconds,
						   kFileCount / add_seconds,
						   submit_seconds,
						   kFileCount / submit_seconds,
						   submitted->Upload.Requests,
						   sync_seconds,
						   kFileCount / sync_seconds,
						   synced->Download.Requests)
	                       .View()));
}

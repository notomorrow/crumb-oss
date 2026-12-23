// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Crumb/Client/Workspace/IgnoreRules.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Client/Workspace/ScanWorkspace.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

using namespace CR;

namespace {



HaveRow SyncTestFile(Workspace& workspace, StringView stream_path, StringView stored, EFileTypeBase base, uint64 change)
{
	HaveRow row;
	const String temp = workspace.MakeTempPath();

	if (!WriteTestFile(temp.View(), stored))
	{
		return row;
	}

	const FileType type = FileType::Default(base);
	Result<PlacedFile> placed = PlaceFile(workspace, temp.View(), stream_path, type);

	if (!placed)
	{
		return row;
	}

	row.Path = stream_path;
	row.Change = static_cast<ChangeId>(change);
	row.ContentId = HashContent(TextBytes(stored));
	row.Size = placed->Size;
	row.WriteTime = placed->WriteTime;
	row.Type = type;

	return row;
}


bool EditTestFile(Workspace& workspace, StringView stream_path, StringView bytes)
{
	const String local = Format("{}/{}", workspace.GetRoot(), stream_path);

	return SetFileReadOnly(local.View(), false).has_value() && WriteTestFile(local.View(), bytes);
}


const WorkspaceFileStatus* FindStatus(const WorkspaceScan& scan, StringView stream_path)
{
	for (const WorkspaceFileStatus& status : scan.Files)
	{
		if (status.StreamPath == stream_path)
		{
			return &status;
		}
	}

	return nullptr;
}


String DescribeStatus(const WorkspaceScan& scan, StringView stream_path)
{
	const WorkspaceFileStatus* status = FindStatus(scan, stream_path);

	if (status == nullptr)
	{
		return "absent";
	}

	switch (status->State)
	{
	case EWorkspaceFileState::Unchanged:
		return "unchanged";
	case EWorkspaceFileState::Opened:
		return status->bDiffersFromBase ? "opened-differs" : "opened-same";
	case EWorkspaceFileState::Hijacked:
		return "hijacked";
	case EWorkspaceFileState::Missing:
		return "missing";
	case EWorkspaceFileState::Untracked:
		return status->bBadName ? "untracked-bad-name" : "untracked";
	}

	return "unknown";
}

OpenedRow MakeOpened(StringView path, EFileAction action, uint64 base, EFileTypeBase type_base)
{
	OpenedRow row;
	row.Path = path;
	row.Action = action;
	row.BaseChange = static_cast<ChangeId>(base);
	row.Type = FileType::Default(type_base);
	row.PendingChange = PendingChangeId{1};

	return row;
}

} // namespace

TEST_CASE("ScanWorkspace: reports every state of the status table")
{
	const TempPath folder("ScanStates", true);
	Result<Workspace> created = Workspace::Create(folder.Sub("Ws").View(), MakeTestConfig(ELineEndings::CRLF));
	REQUIRE(created.has_value());
	Workspace& workspace = *created;
	TaskSystem tasks(TaskSystemDesc{4, 1, 0});

	const EFileTypeBase text = EFileTypeBase::Text;
	const EFileTypeBase binary = EFileTypeBase::Binary;
	Array<HaveRow> rows;
	rows.PushBack(SyncTestFile(workspace, "Same.txt", "same\nlines\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Touched.bin", "binary\r\nbytes", binary, 1));
	rows.PushBack(SyncTestFile(workspace, "EditorCrlf.txt", "a\nb\nc\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "SameSize.bin", "0123456789", binary, 1));
	rows.PushBack(SyncTestFile(workspace, "NewSize.bin", "0123456789", binary, 1));
	rows.PushBack(SyncTestFile(workspace, "Gone.txt", "gone\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Sub/Edit.txt", "edit\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Sub/EditChanged.txt", "edit\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Sub/Deleted.txt", "deleted\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Sub/Stale.txt", "stale\n", text, 5));

	for (const HaveRow& row : rows)
	{
		REQUIRE_FALSE(row.Path.IsEmpty());
	}

	REQUIRE(workspace.GetHaveList().Upsert(Span<const HaveRow>(rows.Data(), rows.Size())).has_value());
	CHECK(ReadTestFile(Format("{}/Same.txt", workspace.GetRoot()).View()) == "same\r\nlines\r\n");

	REQUIRE(EditTestFile(workspace, "Touched.bin", "binary\r\nbytes"));
	REQUIRE(EditTestFile(workspace, "EditorCrlf.txt", "a\nb\r\nc\n"));
	REQUIRE(EditTestFile(workspace, "SameSize.bin", "9876543210"));
	REQUIRE(EditTestFile(workspace, "NewSize.bin", "0123456789+"));
	REQUIRE(RemoveWorkspaceFile(workspace, "Gone.txt").has_value());
	REQUIRE(MakeWritable(workspace, "Sub/Edit.txt").has_value());
	REQUIRE(EditTestFile(workspace, "Sub/EditChanged.txt", "edited\r\n"));
	REQUIRE(RemoveWorkspaceFile(workspace, "Sub/Deleted.txt").has_value());
	REQUIRE(WriteTestFile(Format("{}/Sub/Added.txt", workspace.GetRoot()).View(), "added\n"));
	REQUIRE(WriteTestFile(Format("{}/Untracked.txt", workspace.GetRoot()).View(), "new\n"));
	REQUIRE(WriteTestFile(Format("{}/Scratch.tmp", workspace.GetRoot()).View(), "ignored\n"));
	REQUIRE(WriteTestFile(Format("{}/Cafe\xCC\x81.txt", workspace.GetRoot()).View(), "nfd\n"));
	REQUIRE(WriteTestFile(Format("{}/Logo@2x.png", workspace.GetRoot()).View(), "bad name\n"));

	const OpenedRow opened[] = {
		MakeOpened("Sub/Edit.txt", EFileAction::Edit, 1, text),
		MakeOpened("Sub/EditChanged.txt", EFileAction::Edit, 1, text),
		MakeOpened("Sub/Deleted.txt", EFileAction::Delete, 1, text),
		MakeOpened("Sub/Added.txt", EFileAction::Add, 0, text),
		MakeOpened("Sub/Stale.txt", EFileAction::Edit, 1, text),
	};
	REQUIRE(workspace.GetHaveList().ReplaceOpened(Span<const OpenedRow>(opened, std::size(opened))).has_value());

	Result<IgnoreRules> ignore = IgnoreRules::Parse("*.tmp\n", ".crumbignore");
	REQUIRE(ignore.has_value());

	WorkspaceScanOptions options;
	options.pTasks = &tasks;
	Result<WorkspaceScan> scan = ScanWorkspace(workspace, *ignore, options);
	REQUIRE(scan.has_value());

	CHECK(DescribeStatus(*scan, "Same.txt") == "absent");
	CHECK(DescribeStatus(*scan, "Touched.bin") == "absent");
	CHECK(DescribeStatus(*scan, "EditorCrlf.txt") == "absent");
	CHECK(DescribeStatus(*scan, "SameSize.bin") == "hijacked");
	CHECK(DescribeStatus(*scan, "NewSize.bin") == "hijacked");
	CHECK(DescribeStatus(*scan, "Gone.txt") == "missing");
	CHECK(DescribeStatus(*scan, "Sub/Edit.txt") == "opened-same");
	CHECK(DescribeStatus(*scan, "Sub/EditChanged.txt") == "opened-differs");
	CHECK(DescribeStatus(*scan, "Sub/Deleted.txt") == "opened-differs");
	CHECK(DescribeStatus(*scan, "Sub/Added.txt") == "opened-differs");
	CHECK(DescribeStatus(*scan, "Untracked.txt") == "untracked");
	CHECK(DescribeStatus(*scan, "Scratch.tmp") == "absent");
	CHECK(DescribeStatus(*scan, "Caf\xC3\xA9.txt") == "untracked");
	CHECK(DescribeStatus(*scan, "Logo@2x.png") == "untracked-bad-name");

	const WorkspaceFileStatus* nfd = FindStatus(*scan, "Caf\xC3\xA9.txt");
	REQUIRE(nfd != nullptr);
	CHECK(nfd->LocalPath == "Cafe\xCC\x81.txt");

	const WorkspaceFileStatus* deleted = FindStatus(*scan, "Sub/Deleted.txt");
	REQUIRE(deleted != nullptr);
	CHECK_FALSE(deleted->bOnDisk);
	CHECK(deleted->Opened->Action == EFileAction::Delete);

	const WorkspaceFileStatus* stale = FindStatus(*scan, "Sub/Stale.txt");
	REQUIRE(stale != nullptr);
	CHECK(stale->State == EWorkspaceFileState::Opened);
	CHECK(stale->bNeedsResolve);
	CHECK_FALSE(FindStatus(*scan, "Sub/Edit.txt")->bNeedsResolve);

	const WorkspaceFileStatus* new_size = FindStatus(*scan, "NewSize.bin");
	REQUIRE(new_size != nullptr);
	CHECK_FALSE(new_size->bHashed);
	const WorkspaceFileStatus* same_size = FindStatus(*scan, "SameSize.bin");
	REQUIRE(same_size != nullptr);
	CHECK(same_size->bHashed);
	CHECK(same_size->HashedId == HashContent(TextBytes("9876543210")));

	CHECK(scan->NumHashed == 4);
	CHECK(scan->NumOnDisk == 13);

	for (size_t index = 1; index < scan->Files.Size(); ++index)
	{
		CHECK(FoldPathCase(scan->Files[index - 1].StreamPath.View()) < FoldPathCase(scan->Files[index].StreamPath.View()));
	}

	WorkspaceScanOptions refresh = options;
	refresh.bRefreshWriteTimes = true;
	refresh.bIncludeUnchanged = true;
	Result<WorkspaceScan> refreshed = ScanWorkspace(workspace, *ignore, refresh);
	REQUIRE(refreshed.has_value());
	CHECK(DescribeStatus(*refreshed, "Same.txt") == "unchanged");
	CHECK(DescribeStatus(*refreshed, "EditorCrlf.txt") == "unchanged");
	CHECK(refreshed->NumRefreshed == 2);

	Result<WorkspaceScan> trusted = ScanWorkspace(workspace, *ignore, options);
	REQUIRE(trusted.has_value());
	CHECK(trusted->NumHashed == 2);

	WorkspaceScanOptions only_sub = options;
	only_sub.Folder = "Sub";
	Result<WorkspaceScan> sub = ScanWorkspace(workspace, *ignore, only_sub);
	REQUIRE(sub.has_value());
	CHECK(sub->Files.Size() == 5);
	CHECK(DescribeStatus(*sub, "Untracked.txt") == "absent");
	CHECK(DescribeStatus(*sub, "Sub/Added.txt") == "opened-differs");
}

TEST_CASE("ScanWorkspace: a change that keeps size and write time is found only by verify")
{
	const TempPath folder("ScanVerify", true);
	Result<Workspace> created = Workspace::Create(folder.Sub("Ws").View(), MakeTestConfig(ELineEndings::LF));
	REQUIRE(created.has_value());
	Workspace& workspace = *created;

	const HaveRow row = SyncTestFile(workspace, "Level.bin", "AAAA", EFileTypeBase::Binary, 3);
	REQUIRE_FALSE(row.Path.IsEmpty());
	REQUIRE(workspace.GetHaveList().Upsert(Span<const HaveRow>(&row, 1)).has_value());

	const String local = Format("{}/Level.bin", workspace.GetRoot());
	REQUIRE(EditTestFile(workspace, "Level.bin", "BBBB"));
	REQUIRE(SetWriteTime(local.View(), row.WriteTime).has_value());

	const IgnoreRules ignore;
	Result<WorkspaceScan> quick = ScanWorkspace(workspace, ignore);
	REQUIRE(quick.has_value());
	CHECK(quick->Files.IsEmpty());
	CHECK(quick->NumHashed == 0);

	WorkspaceScanOptions verify;
	verify.bVerify = true;
	Result<WorkspaceScan> verified = ScanWorkspace(workspace, ignore, verify);
	REQUIRE(verified.has_value());
	CHECK(DescribeStatus(*verified, "Level.bin") == "hijacked");
	CHECK(verified->NumHashed == 1);

	REQUIRE(RemoveFile(local.View()));
	REQUIRE(CreateFolders(local.View()).has_value());
	Result<WorkspaceScan> folder_in_way = ScanWorkspace(workspace, ignore);
	REQUIRE(folder_in_way.has_value());
	CHECK(DescribeStatus(*folder_in_way, "Level.bin") == "missing");
}

TEST_CASE("ScanWorkspace: leaves ignored folders unread, except where the workspace has files or a line brings some back")
{
	const TempPath folder("ScanIgnored", true);
	Result<Workspace> created = Workspace::Create(folder.Sub("Ws").View(), MakeTestConfig(ELineEndings::LF));
	REQUIRE(created.has_value());
	Workspace& workspace = *created;
	const EFileTypeBase text = EFileTypeBase::Text;

	Array<HaveRow> rows;
	rows.PushBack(SyncTestFile(workspace, "Tracked/Deep/Edited.txt", "one\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Tracked/Deep/Same.txt", "same\n", text, 1));
	rows.PushBack(SyncTestFile(workspace, "Tracked/Gone.txt", "gone\n", text, 1));

	for (const HaveRow& row : rows)
	{
		REQUIRE_FALSE(row.Path.IsEmpty());
	}

	REQUIRE(workspace.GetHaveList().Upsert(Span<const HaveRow>(rows.Data(), rows.Size())).has_value());
	REQUIRE(EditTestFile(workspace, "Tracked/Deep/Edited.txt", "changed\n"));
	REQUIRE(RemoveWorkspaceFile(workspace, "Tracked/Gone.txt").has_value());

	const auto write = [&](StringView path) {
		const String local = Format("{}/{}", workspace.GetRoot(), path);

		return CreateFolders(FolderOf(local.View())).has_value() && WriteTestFile(local.View(), "x\n");
	};
	REQUIRE(write("Tracked/Deep/Untracked.txt"));
	REQUIRE(write("Tracked/Unread/A.txt"));
	REQUIRE(write("Build/A.txt"));
	REQUIRE(write("Build/Deep/B.txt"));
	REQUIRE(write("Added/New.txt"));
	REQUIRE(write("Added/Other.txt"));
	REQUIRE(write("Logs/Old.txt"));
	REQUIRE(write("Logs/Last.txt"));
	REQUIRE(write("Source/Main.txt"));
	REQUIRE(write("Source/.crumb/State.txt"));

	const OpenedRow opened[] = {MakeOpened("Added/New.txt", EFileAction::Add, 0, text)};
	REQUIRE(workspace.GetHaveList().ReplaceOpened(Span<const OpenedRow>(opened, std::size(opened))).has_value());

	Result<IgnoreRules> ignore =
		IgnoreRules::Parse("/build/\n/tracked/\n/added/\n/logs/\n!Logs/Last.txt\n", ".crumbignore");
	REQUIRE(ignore.has_value());

	WorkspaceScanOptions options;
	options.bIncludeUnchanged = true;
	Result<WorkspaceScan> scan = ScanWorkspace(workspace, *ignore, options);
	REQUIRE(scan.has_value());

	CHECK(DescribeStatus(*scan, "Tracked/Deep/Edited.txt") == "hijacked");
	CHECK(DescribeStatus(*scan, "Tracked/Deep/Same.txt") == "unchanged");
	CHECK(DescribeStatus(*scan, "Tracked/Gone.txt") == "missing");
	CHECK(DescribeStatus(*scan, "Added/New.txt") == "opened-differs");
	CHECK(FindStatus(*scan, "Added/New.txt")->bOnDisk);
	CHECK(DescribeStatus(*scan, "Logs/Last.txt") == "untracked");
	CHECK(DescribeStatus(*scan, "Source/Main.txt") == "untracked");
	CHECK(scan->Files.Size() == 6);

	CHECK(scan->NumOnDisk == 8);

	WorkspaceScanOptions only_tracked = options;
	only_tracked.Folder = "Tracked";
	Result<WorkspaceScan> tracked = ScanWorkspace(workspace, *ignore, only_tracked);
	REQUIRE(tracked.has_value());
	CHECK(tracked->Files.Size() == 3);
	CHECK(tracked->NumOnDisk == 3);
	CHECK(DescribeStatus(*tracked, "Tracked/Deep/Edited.txt") == "hijacked");
}

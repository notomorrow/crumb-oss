// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "MessageTestHelpers.hpp"

#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/PendingChangeMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>
#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>

using namespace CR;
using namespace CR::Test;

namespace {

template <typename T>
bool RecordRoundTrips(const T& record)
{
	ByteWriter writer;
	WriteWire(writer, record);
	MemoryByteReader reader(writer.View());
	T back;

	if (!ReadWire(reader, back, "the record"))
	{
		return false;
	}

	return reader.Remaining() == 0 && back == record;
}

template <typename T>
bool RecordIsRefused(const T& record)
{
	ByteWriter writer;
	WriteWire(writer, record);
	MemoryByteReader reader(writer.View());
	T back;

	return !ReadWire(reader, back, "the record");
}

template <typename T>
bool RecordRefusesEveryCut(const T& record)
{
	ByteWriter writer;
	WriteWire(writer, record);

	for (size_t size = 0; size < writer.Size(); ++size)
	{
		MemoryByteReader reader(writer.View().First(size));
		T back;

		if (ReadWire(reader, back, "the record"))
		{
			return false;
		}
	}

	return true;
}

FileRecord MakeFileRecord(size_t index)
{
	FileRecord record;
	record.StreamPath = Format("Content/Maps/Caf\xC3\xA9_{}.level", index);
	record.File = FileId(1000 + index);
	record.Change = ChangeId(1204);
	record.Action = index % 2 == 0 ? EFileAction::Add : EFileAction::Edit;
	record.Type = FileType::Default(EFileTypeBase::Binary);
	record.ContentId = MakeHash(index);
	record.Size = 10ull * 1024 * 1024 * 1024 + index;

	return record;
}

ChangeRecord MakeChangeRecord(size_t description_size)
{
	ChangeRecord record;
	record.Change = ChangeId(1204);
	record.User = UserId(7);
	record.UserName = "ethan";
	record.WorkspaceName = "ethan-mac-main";
	record.Stream = "//Game/Main";
	record.Time = 1'800'000'000;
	record.Description = MakeText(description_size, 'd');

	return record;
}

WorkspaceRecord MakeWorkspaceRecord(size_t view_lines, size_t line_size)
{
	WorkspaceRecord record;
	record.Workspace = WorkspaceId(5);
	record.Owner = UserId(7);
	record.OwnerName = "ethan";
	record.CreateTime = 1'700'000'000;
	record.Spec.Name = "ethan-mac-main";
	record.Spec.Host = "ethan-mac.local";
	record.Spec.Root = "/Users/ethan/Work/Game";
	record.Spec.Stream = "//Game/Main";

	for (size_t index = 0; index < view_lines; ++index)
	{
		const String path = MakeLongStreamPath(line_size);
		record.Spec.View.PushBack(index % 2 == 0 ? path : Format("-{}", path));
	}

	return record;
}

OpenedRecord MakeOpenedRecord(size_t index)
{
	OpenedRecord record;
	record.StreamPath = Format("Source/File{}.cpp", index);
	record.Workspace = WorkspaceId(5);
	record.WorkspaceName = "ethan-mac-main";
	record.UserName = "ethan";
	record.Change = kDefaultPendingChange;
	record.Action = EFileAction::Add;
	record.Type = FileType::Default(EFileTypeBase::Text);

	return record;
}

PendingChangeRecord MakePendingChangeRecord(size_t description_size)
{
	PendingChangeRecord record;
	record.Change = PendingChangeId(31);
	record.Workspace = WorkspaceId(5);
	record.WorkspaceName = "ethan-mac-main";
	record.UserName = "ethan";
	record.CreateTime = 1'800'000'000;
	record.OpenedCount = 12;
	record.Description = MakeText(description_size, 'd');

	return record;
}

} // namespace

TEST_CASE("Wire records round trip with realistic and boundary content")
{
	CHECK(RecordRoundTrips(MakeFileRecord(3)));

	FileRecord longest = MakeFileRecord(4);
	longest.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);
	longest.Action = EFileAction::Delete;
	longest.ContentId = ContentHash();
	longest.Size = 0;
	CHECK(longest.StreamPath.Size() == kMaxDepotPathSize);
	CHECK(RecordRoundTrips(longest));

	CHECK(RecordRoundTrips(MakeChangeRecord(40)));
	ChangeRecord full = MakeChangeRecord(kMaxWireTextSize);
	full.UserName = MakeText(kMaxWireNameSize, 'u');
	CHECK(RecordRoundTrips(full));
	CHECK(RecordRoundTrips(ChangeRecord{}));

	CHECK(RecordRoundTrips(MakeWorkspaceRecord(3, 20)));
	CHECK(RecordRoundTrips(MakeWorkspaceRecord(kMaxViewLines, kMaxDepotPathSize)));

	OpenedRecord moved = MakeOpenedRecord(1);
	moved.Action = EFileAction::MoveAdd;
	moved.MoveSource = "Source/Old.cpp";
	moved.BaseChange = ChangeId(99);
	moved.bLocked = true;
	moved.Change = PendingChangeId(31);
	moved.HeadChange = ChangeId(120);
	moved.bNeedsResolve = true;
	moved.MoveTarget = "";
	moved.LockWorkspaceName = "ethan-mac-main";
	moved.LockUserName = "ethan";
	moved.LockTime = 1'800'000'000;
	CHECK(RecordRoundTrips(moved));
	CHECK(moved.bNeedsResolve);
	CHECK_FALSE(moved.IsRefused());

	OpenedRecord refused = MakeOpenedRecord(2);
	refused.Action = EFileAction::Edit;
	refused.BaseChange = ChangeId(99);
	refused.HeadChange = ChangeId(120);
	refused.Refusal = EErrorCode::OutOfDate;
	CHECK(RecordRoundTrips(refused));
	CHECK(refused.IsRefused());
	CHECK_FALSE(refused.bNeedsResolve);

	CHECK(RecordRoundTrips(MakePendingChangeRecord(40)));
	CHECK(RecordRoundTrips(PendingChangeRecord{}));
	PendingChangeRecord full_pending = MakePendingChangeRecord(kMaxWireTextSize);
	full_pending.WorkspaceName = MakeText(kMaxWireNameSize, 'w');
	full_pending.UserName = MakeText(kMaxWireNameSize, 'u');
	CHECK(RecordRoundTrips(full_pending));

	RevisionRecord revision;
	revision.Revision = 3;
	revision.Change = ChangeId(1204);
	revision.Action = EFileAction::Integrate;
	revision.Type = FileType::Default(EFileTypeBase::Text);
	revision.ContentId = MakeHash(9);
	revision.Size = 77;
	revision.UserName = "sam";
	revision.WorkspaceName = "sam-pc";
	revision.Time = 1'800'000'000;
	revision.Description = "Merge from Dev";
	revision.SourcePath = "//Game/Dev/Source/Main.cpp";
	revision.SourceChange = ChangeId(1100);
	CHECK(RecordRoundTrips(revision));
	CHECK(RecordRefusesEveryCut(revision));
	CHECK(RecordRefusesEveryCut(MakeFileRecord(1)));
	CHECK(RecordRefusesEveryCut(moved));
	CHECK(RecordRefusesEveryCut(MakeWorkspaceRecord(2, 10)));
	CHECK(RecordRefusesEveryCut(MakeChangeRecord(10)));
	CHECK(RecordRefusesEveryCut(refused));
	CHECK(RecordRefusesEveryCut(MakePendingChangeRecord(10)));
}

TEST_CASE("Wire records refuse bad paths, names, roots, view lines, enums and over-long text")
{
	FileRecord parent = MakeFileRecord(1);
	parent.StreamPath = "Source/../Secret.txt";
	CHECK(RecordIsRefused(parent));

	FileRecord empty_path = MakeFileRecord(1);
	empty_path.StreamPath = "";
	CHECK(RecordIsRefused(empty_path));

	FileRecord too_long = MakeFileRecord(1);
	too_long.StreamPath = MakeLongStreamPath(kMaxDepotPathSize + 1);
	CHECK(RecordIsRefused(too_long));

	FileRecord bad_action = MakeFileRecord(1);
	bad_action.Action = static_cast<EFileAction>(9);
	CHECK(RecordIsRefused(bad_action));

	FileRecord bad_type = MakeFileRecord(1);
	bad_type.Type.Flags = static_cast<EFileTypeFlags>(0x80);
	CHECK(RecordIsRefused(bad_type));

	ChangeRecord no_stream = MakeChangeRecord(5);
	no_stream.Stream = "";
	CHECK(RecordIsRefused(no_stream));

	ChangeRecord bad_root = MakeChangeRecord(5);
	bad_root.Stream = "//Game";
	CHECK(RecordIsRefused(bad_root));
	bad_root.Stream = "Game/Main";
	CHECK(RecordIsRefused(bad_root));
	bad_root.Stream = "//Game/Main/Source";
	CHECK(RecordIsRefused(bad_root));

	ChangeRecord long_description = MakeChangeRecord(kMaxWireTextSize + 1);
	CHECK(RecordIsRefused(long_description));

	ChangeRecord long_user = MakeChangeRecord(5);
	long_user.UserName = MakeText(kMaxWireNameSize + 1, 'u');
	CHECK(RecordIsRefused(long_user));

	CHECK(RecordIsRefused(MakeWorkspaceRecord(kMaxViewLines + 1, 10)));

	WorkspaceRecord depot_line = MakeWorkspaceRecord(1, 10);
	depot_line.Spec.View[0] = "//Game/Main/...";
	CHECK(RecordIsRefused(depot_line));

	WorkspaceRecord slash_name = MakeWorkspaceRecord(1, 10);
	slash_name.Spec.Name = "ethan/main";
	CHECK(RecordIsRefused(slash_name));

	WorkspaceRecord device_name = MakeWorkspaceRecord(1, 10);
	device_name.Spec.Name = "COM1";
	CHECK(RecordIsRefused(device_name));

	WorkspaceRecord long_root = MakeWorkspaceRecord(1, 10);
	long_root.Spec.Root = MakeText(kMaxLocalPathSize + 1, 'r');
	CHECK(RecordIsRefused(long_root));

	OpenedRecord bad_source = MakeOpenedRecord(1);
	bad_source.MoveSource = "/Absolute";
	CHECK(RecordIsRefused(bad_source));

	RevisionRecord bad_depot_source;
	bad_depot_source.SourcePath = "Game/Dev/Main.cpp";
	CHECK(RecordIsRefused(bad_depot_source));

	ByteWriter bool_two;
	WriteWire(bool_two, MakeOpenedRecord(1));
	const size_t locked_offset = bool_two.Size() - (1 + 8 + 1 + 4 + 4 + 8 + 4 + 2);
	ByteBuffer bytes = bool_two.TakeBuffer();
	bytes.ToByteView()[locked_offset] = std::byte(2);
	MemoryByteReader reader(bytes.ToByteView());
	OpenedRecord back;
	CHECK_FALSE(ReadWire(reader, back, "the record").has_value());

	OpenedRecord unknown_refusal = MakeOpenedRecord(1);
	unknown_refusal.Refusal = static_cast<EErrorCode>(999);
	CHECK(RecordIsRefused(unknown_refusal));

	OpenedRecord long_lock_workspace = MakeOpenedRecord(1);
	long_lock_workspace.LockWorkspaceName = MakeText(kMaxWireNameSize + 1, 'l');
	CHECK(RecordIsRefused(long_lock_workspace));

	PendingChangeRecord long_pending = MakePendingChangeRecord(kMaxWireTextSize + 1);
	CHECK(RecordIsRefused(long_pending));

	PendingChangeRecord long_pending_user = MakePendingChangeRecord(5);
	long_pending_user.UserName = MakeText(kMaxWireNameSize + 1, 'u');
	CHECK(RecordIsRefused(long_pending_user));
}

TEST_CASE("A full frame of each record kind at its largest fits one frame")
{
	MemoryFramePipe pipe;

	ListFilesResponse files;
	FileRecord longest = MakeFileRecord(0);
	longest.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);

	for (size_t index = 0; index < kMaxFileRecordsPerFrame; ++index)
	{
		files.Files.PushBack(longest);
	}

	CHECK(Encode(files).Size() <= kMaxFramePayload);
	REQUIRE(SendMessage(pipe.Server(), 1, files).has_value());
	Result<ListFilesResponse, RemoteError> files_back = ReceiveMessage<ListFilesResponse>(pipe.Client(), 1);
	REQUIRE(files_back.has_value());
	CHECK(files_back->Files.Size() == kMaxFileRecordsPerFrame);

	ListChangesResponse changes;
	ChangeRecord change = MakeChangeRecord(kMaxWireTextSize);
	change.UserName = MakeText(kMaxWireNameSize, 'u');
	change.WorkspaceName = MakeText(kMaxWireNameSize, 'w');

	for (size_t index = 0; index < kMaxChangeRecordsPerFrame; ++index)
	{
		changes.Changes.PushBack(change);
	}

	CHECK(Encode(changes).Size() <= kMaxFramePayload);
	CHECK(RoundTrips(changes));

	ListWorkspacesResponse workspaces;
	const WorkspaceRecord workspace = MakeWorkspaceRecord(kMaxViewLines, kMaxDepotPathSize);

	for (size_t index = 0; index < kMaxWorkspaceRecordsPerFrame; ++index)
	{
		workspaces.Workspaces.PushBack(workspace);
	}

	CHECK(Encode(workspaces).Size() <= kMaxFramePayload);
	CHECK(RoundTrips(workspaces));

	ListOpenedResponse opened;
	OpenedRecord wide = MakeOpenedRecord(0);
	wide.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);
	wide.MoveSource = MakeLongStreamPath(kMaxDepotPathSize);
	wide.WorkspaceName = MakeText(kMaxWireNameSize, 'w');
	wide.UserName = MakeText(kMaxWireNameSize, 'u');
	wide.LockWorkspaceName = MakeText(kMaxWireNameSize, 'l');
	wide.LockUserName = MakeText(kMaxWireNameSize, 'm');
	wide.MoveTarget = MakeLongStreamPath(kMaxDepotPathSize);

	for (size_t index = 0; index < kMaxOpenedRecordsPerFrame; ++index)
	{
		opened.Files.PushBack(wide);
	}

	CHECK(Encode(opened).Size() <= kMaxFramePayload);
	CHECK(RoundTrips(opened));

	ListPendingChangesResponse pending;
	PendingChangeRecord change_pending = MakePendingChangeRecord(kMaxWireTextSize);
	change_pending.WorkspaceName = MakeText(kMaxWireNameSize, 'w');
	change_pending.UserName = MakeText(kMaxWireNameSize, 'u');

	for (size_t index = 0; index < kMaxPendingChangeRecordsPerFrame; ++index)
	{
		pending.Changes.PushBack(change_pending);
	}

	CHECK(Encode(pending).Size() <= kMaxFramePayload);
	CHECK(RoundTrips(pending));
}

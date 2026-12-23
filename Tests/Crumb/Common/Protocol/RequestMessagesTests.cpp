// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "MessageTestHelpers.hpp"

#include <Core/Format.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Protocol/AdminMessages.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/OpeningMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WorkspaceMessages.hpp>

using namespace CR;
using namespace CR::Test;

namespace {

WorkspaceSpec MakeSpec()
{
	WorkspaceSpec spec;
	spec.Name = "ethan-mac-main";
	spec.Host = "ethan-mac.local";
	spec.Root = "/Users/ethan/Work/Caf\xC3\xA9 Game";
	spec.Stream = "//Game/Main";
	spec.View.PushBack("...");
	spec.View.PushBack("-Content/Cinematics/...");
	spec.View.PushBack("Content/Maps/*.level");

	return spec;
}

WorkspaceRecord MakeRecord()
{
	WorkspaceRecord record;
	record.Workspace = WorkspaceId(5);
	record.Owner = UserId(7);
	record.OwnerName = "ethan";
	record.CreateTime = 1'700'000'000;
	record.Spec = MakeSpec();

	return record;
}

FileRecord MakeFile(size_t index)
{
	FileRecord record;
	record.StreamPath = Format("Source/Module{}/File{}.cpp", index / 100, index);
	record.File = FileId(index + 1);
	record.Change = ChangeId(12);
	record.Type = FileType::Default(EFileTypeBase::Text);
	record.ContentId = MakeHash(index);
	record.Size = index * 13;

	return record;
}

ChangeRecord MakeChange(uint64 number)
{
	ChangeRecord change;
	change.Change = ChangeId(number);
	change.User = UserId(7);
	change.UserName = "ethan";
	change.WorkspaceName = "ethan-mac-main";
	change.Stream = "//Game/Main";
	change.Time = 1'800'000'000 + number;
	change.Description = "Fix the forest map's lighting\n\nAnd the \xE2\x80\x9C"
						 "fog\xE2\x80\x9D too.";

	return change;
}

OpenedRecord MakeOpened(size_t index)
{
	OpenedRecord opened;
	opened.StreamPath = Format("Content/Maps/Map{}.level", index);
	opened.Workspace = WorkspaceId(5);
	opened.WorkspaceName = "ethan-mac-main";
	opened.UserName = "ethan";
	opened.Action = EFileAction::Add;
	opened.Type = FileType::Default(EFileTypeBase::Binary);

	return opened;
}

OpenedRecord MakeLockedOpened(size_t index)
{
	OpenedRecord opened = MakeOpened(index);
	opened.Action = EFileAction::Edit;
	opened.Change = PendingChangeId(31);
	opened.BaseChange = ChangeId(1200);
	opened.HeadChange = ChangeId(1204);
	opened.bNeedsResolve = true;
	opened.bLocked = true;
	opened.LockWorkspaceName = opened.WorkspaceName;
	opened.LockUserName = opened.UserName;
	opened.LockTime = 1'800'000'000;

	return opened;
}

OpenedRecord MakeRefusedOpened(size_t index)
{
	OpenedRecord opened = MakeOpened(index);
	opened.Action = EFileAction::Edit;
	opened.BaseChange = ChangeId(1200);
	opened.HeadChange = ChangeId(1204);
	opened.LockWorkspaceName = "sam-pc";
	opened.LockUserName = "sam";
	opened.LockTime = 1'800'000'000;
	opened.Refusal = EErrorCode::LockedByOther;

	return opened;
}


OpenedRecord MakeLargestOpened()
{
	OpenedRecord opened = MakeLockedOpened(0);
	opened.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);
	opened.WorkspaceName = MakeText(kMaxWireNameSize, 'w');
	opened.UserName = MakeText(kMaxWireNameSize, 'u');
	opened.Action = EFileAction::MoveAdd;
	opened.MoveSource = MakeLongStreamPath(kMaxDepotPathSize - 1);
	opened.LockWorkspaceName = MakeText(kMaxWireNameSize, 'l');
	opened.LockUserName = MakeText(kMaxWireNameSize, 'm');
	opened.MoveTarget = MakeLongStreamPath(kMaxDepotPathSize - 2);

	return opened;
}


ListOpenedResponse OpenedRecordOnly(const OpenedRecord& record)
{
	ListOpenedResponse response;
	response.Files.PushBack(record);

	return response;
}

MoveFileEntry MakeMove(StringView source, StringView target)
{
	MoveFileEntry entry;
	entry.SourcePath = source;
	entry.SourceBaseChange = ChangeId(1200);
	entry.TargetPath = target;

	return entry;
}

RevisionRecord MakeRevision(uint32 number)
{
	RevisionRecord revision;
	revision.Revision = number;
	revision.Change = ChangeId(100 + number);
	revision.Action = number == 1 ? EFileAction::Add : EFileAction::Edit;
	revision.Type = FileType::Default(EFileTypeBase::Text);
	revision.ContentId = MakeHash(number);
	revision.Size = 4096;
	revision.UserName = "sam";
	revision.WorkspaceName = "sam-pc";
	revision.Time = 1'800'000'000;
	revision.Description = "Edit";

	return revision;
}

Array<String> MakePatterns(size_t count)
{
	Array<String> patterns;

	for (size_t index = 0; index < count; ++index)
	{
		patterns.PushBack(Format("Source/Dir{}/...", index));
	}

	return patterns;
}

} // namespace

TEST_CASE("Workspace messages round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	CreateWorkspaceRequest create;
	create.Workspace = MakeSpec();
	CHECK(RoundTrips(create));
	CHECK(RejectsCutsAndTrailing(create));

	CreateWorkspaceResponse created;
	created.Workspace = MakeRecord();
	created.bCreated = true;
	CHECK(RoundTrips(created));
	CHECK(RejectsCutsAndTrailing(created));

	UpdateWorkspaceRequest update;
	update.Workspace = MakeSpec();
	update.Workspace.View.Clear();
	CHECK(RoundTrips(update));
	CHECK(RejectsCutsAndTrailing(update));

	UpdateWorkspaceResponse updated;
	updated.Workspace = MakeRecord();
	CHECK(RoundTrips(updated));
	CHECK(RejectsCutsAndTrailing(updated));

	DeleteWorkspaceRequest remove;
	remove.Name = "ethan-mac-main";
	remove.bForce = true;
	CHECK(RoundTrips(remove));
	CHECK(RejectsCutsAndTrailing(remove));

	DeleteWorkspaceResponse removed;
	removed.bDeleted = true;
	removed.RevertedCount = 12;
	CHECK(RoundTrips(removed));
	CHECK(RejectsCutsAndTrailing(removed));

	ListWorkspacesRequest list;
	CHECK(RoundTrips(list));
	list.OwnerName = "ethan";
	list.Stream = "//Game/Main";
	CHECK(RoundTrips(list));
	CHECK(RejectsCutsAndTrailing(list));

	ListWorkspacesResponse listed;
	listed.Workspaces.PushBack(MakeRecord());
	listed.Workspaces.PushBack(MakeRecord());
	CHECK(RoundTrips(listed));
	CHECK(RejectsCutsAndTrailing(listed));

	SUBCASE("Out of bounds")
	{
		CreateWorkspaceRequest long_name;
		long_name.Workspace = MakeSpec();
		long_name.Workspace.Name = MakeText(kMaxWireNameSize + 1, 'n');
		CHECK(IsRefused(long_name));

		CreateWorkspaceRequest no_name;
		no_name.Workspace = MakeSpec();
		no_name.Workspace.Name = "";
		CHECK(IsRefused(no_name));

		CreateWorkspaceRequest bad_stream;
		bad_stream.Workspace = MakeSpec();
		bad_stream.Workspace.Stream = "//Game/Main/";
		CHECK(IsRefused(bad_stream));

		DeleteWorkspaceRequest bad_bool;
		bad_bool.Name = "a";
		ByteBuffer bytes = Encode(bad_bool);
		bytes.ToByteView()[bytes.Size() - 1] = std::byte(7);
		CHECK_FALSE(DecodeMessage<DeleteWorkspaceRequest>(bytes.ToByteView()).has_value());

		ListWorkspacesResponse too_many;

		for (size_t index = 0; index <= kMaxWorkspaceRecordsPerFrame; ++index)
		{
			too_many.Workspaces.PushBack(MakeRecord());
		}

		CHECK(IsRefused(too_many));

		ByteWriter huge_count;
		huge_count.Write(uint32(0xFFFFFFFF));
		CHECK_FALSE(DecodeMessage<ListWorkspacesResponse>(huge_count.View()).has_value());
	}
}

TEST_CASE("History messages round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	ListFilesRequest files;
	files.Stream = "//Game/Main";
	files.Change = kHeadChange;
	files.View = MakeSpec().View;
	files.Patterns.PushBack("Source/...");
	CHECK(RoundTrips(files));
	CHECK(RejectsCutsAndTrailing(files));

	ListFilesResponse listed;
	listed.Change = ChangeId(1204);

	for (size_t index = 0; index < 50; ++index)
	{
		listed.Files.PushBack(MakeFile(index));
	}

	CHECK(RoundTrips(listed));
	CHECK(RejectsCutsAndTrailing(listed, 7));

	ListChangedFilesRequest changed;
	changed.Stream = "//Game/Main";
	changed.FromChange = ChangeId(1100);
	changed.ToChange = ChangeId(1204);
	CHECK(RoundTrips(changed));
	CHECK(RejectsCutsAndTrailing(changed));

	ListChangedFilesResponse changed_files;
	changed_files.ToChange = ChangeId(1204);
	FileRecord gone = MakeFile(3);
	gone.Action = EFileAction::Delete;
	gone.ContentId = ContentHash();
	gone.Size = 0;
	changed_files.Files.PushBack(gone);
	changed_files.Files.PushBack(MakeFile(4));
	CHECK(RoundTrips(changed_files));
	CHECK(RejectsCutsAndTrailing(changed_files));

	ListChangesRequest changes;
	changes.Stream = "//Game/Main";
	changes.Patterns.PushBack("Content/Maps/Forest.level");
	changes.MaxChanges = 20;
	changes.DescriptionLimit = 80;
	CHECK(RoundTrips(changes));
	CHECK(RejectsCutsAndTrailing(changes));

	ListChangesResponse listed_changes;
	listed_changes.Changes.PushBack(MakeChange(1204));
	listed_changes.Changes.PushBack(MakeChange(1203));
	CHECK(RoundTrips(listed_changes));
	CHECK(RejectsCutsAndTrailing(listed_changes));

	DescribeChangeRequest describe;
	describe.Change = ChangeId(1204);
	CHECK(RoundTrips(describe));
	CHECK(RejectsCutsAndTrailing(describe));

	DescribeChangeResponse described;
	described.Change = MakeChange(1204);
	described.Files.PushBack(MakeFile(1));
	CHECK(RoundTrips(described));
	CHECK(RejectsCutsAndTrailing(described));

	DescribeChangeResponse later_frame;
	later_frame.Files.PushBack(MakeFile(2));
	CHECK(RoundTrips(later_frame));

	FileLogRequest log;
	log.Stream = "//Game/Main";
	log.StreamPath = "Source/Main.cpp";
	log.MaxRevisions = 10;
	CHECK(RoundTrips(log));
	CHECK(RejectsCutsAndTrailing(log));

	FileLogResponse logged;
	logged.File = FileId(77);
	logged.Revisions.PushBack(MakeRevision(2));
	logged.Revisions.PushBack(MakeRevision(1));
	CHECK(RoundTrips(logged));
	CHECK(RejectsCutsAndTrailing(logged));

	SUBCASE("Out of bounds")
	{
		ListFilesRequest no_stream;
		CHECK(IsRefused(no_stream));

		ListFilesRequest too_many_patterns = files;
		too_many_patterns.Patterns = MakePatterns(kMaxPatternsPerRequest + 1);
		CHECK(IsRefused(too_many_patterns));
		too_many_patterns.Patterns = MakePatterns(kMaxPatternsPerRequest);
		CHECK(RoundTrips(too_many_patterns));

		ListFilesRequest depot_pattern = files;
		depot_pattern.Patterns[0] = "//Game/Main/...";
		CHECK(IsRefused(depot_pattern));

		ListFilesRequest too_many_lines = files;
		too_many_lines.View.Clear();

		for (size_t index = 0; index <= kMaxViewLines; ++index)
		{
			too_many_lines.View.PushBack("...");
		}

		CHECK(IsRefused(too_many_lines));

		ListFilesResponse too_many_files;

		for (size_t index = 0; index <= kMaxFileRecordsPerFrame; ++index)
		{
			too_many_files.Files.PushBack(MakeFile(index));
		}

		CHECK(IsRefused(too_many_files));

		ListChangesResponse too_many_changes;

		for (size_t index = 0; index <= kMaxChangeRecordsPerFrame; ++index)
		{
			too_many_changes.Changes.PushBack(MakeChange(index + 1));
		}

		CHECK(IsRefused(too_many_changes));

		FileLogResponse too_many_revisions;

		for (uint32 index = 0; index <= kMaxRevisionRecordsPerFrame; ++index)
		{
			too_many_revisions.Revisions.PushBack(MakeRevision(index + 1));
		}

		CHECK(IsRefused(too_many_revisions));

		DescribeChangeResponse long_description;
		long_description.Change = MakeChange(5);
		long_description.Change.Description = MakeText(kMaxWireTextSize + 1, 'x');
		CHECK(IsRefused(long_description));

		FileLogRequest pattern_path = log;
		pattern_path.StreamPath = "Source/...";
		CHECK(IsRefused(pattern_path));
	}
}

TEST_CASE("Opening messages round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	OpenFilesRequest open;
	open.Change = kDefaultPendingChange;
	open.Action = EFileAction::Add;

	for (size_t index = 0; index < 3; ++index)
	{
		OpenFileEntry entry;
		entry.StreamPath = Format("Content/Maps/Map{}.level", index);
		entry.Type = FileType::Default(EFileTypeBase::Binary);
		entry.bTypeFromUser = index == 1;
		open.Files.PushBack(entry);
	}

	CHECK(RoundTrips(open));
	CHECK(RejectsCutsAndTrailing(open));

	OpenFilesRequest edit;
	edit.Change = PendingChangeId(31);
	edit.Action = EFileAction::Edit;
	OpenFileEntry edited;
	edited.StreamPath = "Source/Main.cpp";
	edited.BaseChange = ChangeId(1200);
	edit.Files.PushBack(edited);
	CHECK(RoundTrips(edit));
	edit.Action = EFileAction::Delete;
	CHECK(RoundTrips(edit));

	OpenFilesResponse opened;
	opened.Files.PushBack(MakeOpened(0));
	opened.Files.PushBack(MakeLockedOpened(1));
	opened.Files.PushBack(MakeRefusedOpened(2));
	CHECK(RoundTrips(opened));
	CHECK(RejectsCutsAndTrailing(opened, 3));

	MoveFilesRequest move;
	move.Change = PendingChangeId(31);
	move.Files.PushBack(MakeMove("Source/Old.cpp", "Source/New.cpp"));
	move.Files.PushBack(MakeMove("Source/hash.hpp", "Source/Hash.hpp"));
	move.Files[1].bTypeFromUser = true;
	move.Files[1].Type = FileType::Default(EFileTypeBase::Binary);
	CHECK(RoundTrips(move));
	CHECK(RejectsCutsAndTrailing(move));

	MoveFilesResponse moved;
	MovedFileRecord whole;
	whole.Target = MakeOpened(1);
	whole.Target.Action = EFileAction::MoveAdd;
	whole.Target.MoveSource = "Source/Old.cpp";
	whole.bSourceOpened = true;
	whole.Source = MakeOpened(2);
	whole.Source.Action = EFileAction::MoveDelete;
	whole.Source.MoveTarget = "Source/New.cpp";
	moved.Files.PushBack(whole);
	MovedFileRecord case_only;
	case_only.Target = MakeOpened(3);
	case_only.Target.Action = EFileAction::MoveAdd;
	case_only.Target.StreamPath = "Source/Hash.hpp";
	case_only.Target.MoveSource = "Source/hash.hpp";
	moved.Files.PushBack(case_only);
	MovedFileRecord refused;
	refused.Target = MakeRefusedOpened(4);
	moved.Files.PushBack(refused);
	CHECK(RoundTrips(moved));
	CHECK(RejectsCutsAndTrailing(moved, 5));

	RevertFilesRequest revert;
	revert.Patterns.PushBack("Content/...");
	revert.bOnlyChange = true;
	revert.Change = PendingChangeId(31);
	CHECK(RoundTrips(revert));
	CHECK(RejectsCutsAndTrailing(revert));

	RevertFilesResponse reverted;
	reverted.Reverted.PushBack(MakeOpened(4));
	reverted.Reverted.PushBack(MakeLockedOpened(5));
	CHECK(RoundTrips(reverted));
	CHECK(RejectsCutsAndTrailing(reverted, 3));

	ReopenFilesRequest reopen;
	reopen.Patterns.PushBack("Source/...");
	reopen.bSetChange = true;
	reopen.Change = PendingChangeId(40);
	CHECK(RoundTrips(reopen));
	CHECK(RejectsCutsAndTrailing(reopen));
	reopen.bSetChange = false;
	reopen.bSetType = true;
	reopen.Type = FileType::Default(EFileTypeBase::Binary);
	CHECK(RoundTrips(reopen));

	ReopenFilesResponse reopened;
	reopened.Files.PushBack(MakeOpened(6));
	reopened.Files.PushBack(MakeRefusedOpened(7));
	CHECK(RoundTrips(reopened));
	CHECK(RejectsCutsAndTrailing(reopened, 3));

	LockFilesRequest lock;
	lock.Patterns.PushBack("Content/Maps/Forest.level");
	CHECK(RoundTrips(lock));
	CHECK(RejectsCutsAndTrailing(lock));

	LockFilesResponse locked;
	locked.Files.PushBack(MakeLockedOpened(8));
	locked.Files.PushBack(MakeRefusedOpened(9));
	CHECK(RoundTrips(locked));
	CHECK(RejectsCutsAndTrailing(locked, 3));

	UnlockFilesRequest unlock;
	unlock.Patterns.PushBack("Content/...");
	unlock.bForce = true;
	CHECK(RoundTrips(unlock));
	CHECK(RejectsCutsAndTrailing(unlock));

	UnlockFilesResponse unlocked;
	CHECK(RoundTrips(unlocked));
	unlocked.Unlocked.PushBack(MakeOpened(10));
	unlocked.Broken.PushBack(MakeLockedOpened(11));
	unlocked.Broken[0].WorkspaceName = "sam-pc";
	unlocked.Broken[0].UserName = "sam";
	unlocked.Broken[0].LockWorkspaceName = "sam-pc";
	unlocked.Broken[0].LockUserName = "sam";
	CHECK(RoundTrips(unlocked));
	CHECK(RejectsCutsAndTrailing(unlocked, 3));

	ListOpenedRequest list;
	list.bAllWorkspaces = true;
	CHECK(RoundTrips(list));
	CHECK(RejectsCutsAndTrailing(list));
	list.bOnlyChange = true;
	list.Change = PendingChangeId(31);
	list.Patterns = MakePatterns(2);
	CHECK(RoundTrips(list));
	CHECK(RejectsCutsAndTrailing(list));

	ListOpenedResponse listed;
	listed.Files.PushBack(MakeOpened(9));
	listed.Files.PushBack(MakeLockedOpened(12));
	CHECK(RoundTrips(listed));
	CHECK(RejectsCutsAndTrailing(listed, 3));

	SUBCASE("Out of bounds")
	{
		OpenFilesRequest none;
		CHECK(IsRefused(none));

		OpenFilesRequest too_many = open;
		too_many.Files.Clear();

		for (size_t index = 0; index <= kMaxOpenedRecordsPerFrame; ++index)
		{
			OpenFileEntry entry;
			entry.StreamPath = MakeLongStreamPath(kMaxDepotPathSize - 8 + index % 8);
			too_many.Files.PushBack(entry);
		}

		CHECK(IsRefused(too_many));
		too_many.Files.PopBack();
		CHECK(RoundTrips(too_many));

		OpenFilesRequest pattern = open;
		pattern.Files[0].StreamPath = "Content/*.level";
		CHECK(IsRefused(pattern));

		OpenFilesRequest bad_action = open;
		bad_action.Action = static_cast<EFileAction>(200);
		CHECK(IsRefused(bad_action));

		for (const EFileAction action : {EFileAction::MoveAdd, EFileAction::MoveDelete, EFileAction::Branch, EFileAction::Integrate})
		{
			OpenFilesRequest move_action = open;
			move_action.Action = action;
			CHECK(IsRefused(move_action));
		}

		MoveFilesRequest no_moves;
		CHECK(IsRefused(no_moves));

		MoveFilesRequest onto_itself;
		onto_itself.Files.PushBack(MakeMove("Source/A.cpp", "Source/A.cpp"));
		CHECK(IsRefused(onto_itself));

		MoveFilesRequest bad_target;
		bad_target.Files.PushBack(MakeMove("Source/A.cpp", "Source/../A.cpp"));
		CHECK(IsRefused(bad_target));

		MoveFilesRequest too_many_moves;

		for (size_t index = 0; index <= kMaxMoveFilesPerRequest; ++index)
		{
			too_many_moves.Files.PushBack(
				MakeMove(MakeLongStreamPath(kMaxDepotPathSize).View(), Format("Moved/F{}.txt", index).View()));
		}

		CHECK(IsRefused(too_many_moves));
		too_many_moves.Files.PopBack();
		CHECK(RoundTrips(too_many_moves));

		MoveFilesResponse too_many_moved;
		MovedFileRecord biggest;
		biggest.Target = MakeLargestOpened();
		biggest.bSourceOpened = true;
		biggest.Source = MakeLargestOpened();

		for (size_t index = 0; index <= kMaxMoveFilesPerRequest; ++index)
		{
			too_many_moved.Files.PushBack(biggest);
		}

		CHECK(IsRefused(too_many_moved));
		too_many_moved.Files.PopBack();
		CHECK(RoundTrips(too_many_moved));

		MoveFilesResponse bad_source_flag = moved;
		ByteBuffer flag_bytes = Encode(bad_source_flag);
		const size_t flag_offset = Encode(OpenedRecordOnly(whole.Target)).Size();
		flag_bytes.ToByteView()[flag_offset] = std::byte(2);
		CHECK_FALSE(DecodeMessage<MoveFilesResponse>(flag_bytes.ToByteView()).has_value());

		RevertFilesRequest no_patterns;
		CHECK(IsRefused(no_patterns));

		RevertFilesRequest too_many_patterns;
		too_many_patterns.Patterns = MakePatterns(kMaxPatternsPerRequest + 1);
		CHECK(IsRefused(too_many_patterns));

		ReopenFilesRequest no_change = reopen;
		no_change.bSetType = false;
		no_change.bSetChange = false;
		CHECK(IsRefused(no_change));

		ReopenFilesRequest reopen_nothing;
		reopen_nothing.bSetChange = true;
		CHECK(IsRefused(reopen_nothing));

		ReopenFilesRequest bad_type = reopen;
		bad_type.Type.Flags = static_cast<EFileTypeFlags>(0x80);
		CHECK(IsRefused(bad_type));

		LockFilesRequest lock_nothing;
		CHECK(IsRefused(lock_nothing));

		UnlockFilesRequest unlock_nothing;
		unlock_nothing.bForce = true;
		CHECK(IsRefused(unlock_nothing));

		UnlockFilesResponse too_many_unlocked;

		for (size_t index = 0; index <= kMaxOpenedRecordsPerFrame; ++index)
		{
			(index % 2 == 0 ? too_many_unlocked.Unlocked : too_many_unlocked.Broken).PushBack(MakeOpened(index));
		}

		CHECK(IsRefused(too_many_unlocked));
		too_many_unlocked.Broken.PopBack();
		CHECK(RoundTrips(too_many_unlocked));

		ListOpenedResponse too_many_opened;

		for (size_t index = 0; index <= kMaxOpenedRecordsPerFrame; ++index)
		{
			too_many_opened.Files.PushBack(MakeLargestOpened());
		}

		CHECK(IsRefused(too_many_opened));
		too_many_opened.Files.PopBack();
		CHECK(RoundTrips(too_many_opened));

		ListOpenedResponse unknown_refusal;
		unknown_refusal.Files.PushBack(MakeOpened(1));
		unknown_refusal.Files[0].Refusal = static_cast<EErrorCode>(999);
		CHECK(IsRefused(unknown_refusal));

		ListOpenedResponse bad_move_target;
		bad_move_target.Files.PushBack(MakeOpened(1));
		bad_move_target.Files[0].MoveTarget = "../Out.cpp";
		CHECK(IsRefused(bad_move_target));

		ListOpenedResponse long_lock_name;
		long_lock_name.Files.PushBack(MakeLockedOpened(1));
		long_lock_name.Files[0].LockUserName = MakeText(kMaxWireNameSize + 1, 'u');
		CHECK(IsRefused(long_lock_name));
	}
}

TEST_CASE("Admin messages round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	CreateDepotRequest depot;
	depot.Name = "Game";
	CHECK(RoundTrips(depot));
	CHECK(RejectsCutsAndTrailing(depot));

	CreateDepotResponse created_depot;
	created_depot.Depot = DepotId(1);
	created_depot.MainStream = StreamId(1);
	created_depot.MainStreamRoot = "//Game/Main";
	created_depot.bCreated = true;
	CHECK(RoundTrips(created_depot));
	CHECK(RejectsCutsAndTrailing(created_depot));

	CreateUserRequest user;
	user.Name = "sam";
	user.Password = "correct horse \xC3\xA9";
	CHECK(RoundTrips(user));
	CHECK(RejectsCutsAndTrailing(user));

	CreateUserResponse created_user;
	created_user.User = UserId(2);
	CHECK(RoundTrips(created_user));
	CHECK(RejectsCutsAndTrailing(created_user));

	GetServerInfoRequest info;
	CHECK(RoundTrips(info));
	CHECK(Encode(info).Size() == 0);
	CHECK(RejectsCutsAndTrailing(info));

	GetServerInfoResponse server;
	server.ServerId = UUID(1, 2);
	server.CrumbVersion = "0.1.0";
	server.ProtocolVersion = 1;
	server.ServerTime = 1'800'000'000;
	server.LatestChange = ChangeId(1204);
	server.UserName = "ethan";
	server.WorkspaceName = "ethan-mac-main";
	server.Streams.PushBack("//Game/Main");
	server.Streams.PushBack("//Tools/Main");
	CHECK(RoundTrips(server));
	CHECK(RejectsCutsAndTrailing(server));

	SUBCASE("Out of bounds")
	{
		CreateDepotRequest slash;
		slash.Name = "Game/Main";
		CHECK(IsRefused(slash));

		CreateDepotRequest long_name;
		long_name.Name = MakeText(kMaxWireNameSize + 1, 'g');
		CHECK(IsRefused(long_name));

		CreateUserRequest long_password = user;
		long_password.Password = MakeText(kMaxWireSecretSize + 1, 'p');
		CHECK(IsRefused(long_password));

		GetServerInfoResponse too_many = server;
		too_many.Streams.Clear();

		for (size_t index = 0; index <= kMaxServerInfoStreams; ++index)
		{
			too_many.Streams.PushBack(Format("//D{}/Main", index));
		}

		CHECK(IsRefused(too_many));
	}
}

TEST_CASE("A streamed listing arrives over several frames, and an Error frame or a failing handler ends it")
{
	MemoryFramePipe pipe;
	const size_t total = 2 * kMaxFileRecordsPerFrame + 500;
	size_t sent = 0;

	while (sent < total)
	{
		ListFilesResponse frame;
		frame.Change = ChangeId(1204);

		while (sent < total && frame.Files.Size() < kMaxFileRecordsPerFrame)
		{
			frame.Files.PushBack(MakeFile(sent));
			++sent;
		}

		REQUIRE(SendMessage(pipe.Server(), 3, frame, sent < total ? EFrameFlags::More : EFrameFlags::None).has_value());
	}

	size_t received = 0;
	Result<size_t, RemoteError> frames =
		ReceiveMessageStream<ListFilesResponse>(pipe.Client(), 3, [&received](ListFilesResponse&& frame) -> Result<> {
			for (const FileRecord& file : frame.Files)
			{
				if (file != MakeFile(received))
				{
					return CR_MAKE_ERROR("File {} came back different", received);
				}

				++received;
			}

			return {};
		});
	REQUIRE(frames.has_value());
	CHECK(*frames == 3);
	CHECK(received == total);
	CHECK(pipe.PendingToClient() == 0);

	ListFilesResponse first;
	first.Files.PushBack(MakeFile(0));
	REQUIRE(SendMessage(pipe.Server(), 4, first, EFrameFlags::More).has_value());
	REQUIRE(SendError(pipe.Server(), 4, EMessageType::ListFiles, EErrorCode::NotFound, "No such stream").has_value());
	Result<size_t, RemoteError> failed =
		ReceiveMessageStream<ListFilesResponse>(pipe.Client(), 4, [](ListFilesResponse&&) -> Result<> { return {}; });
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Code() == EErrorCode::NotFound);

	for (int index = 0; index < 3; ++index)
	{
		REQUIRE(SendMessage(pipe.Server(), 5, first, index < 2 ? EFrameFlags::More : EFrameFlags::None).has_value());
	}

	REQUIRE(SendMessage(pipe.Server(), 6, first).has_value());
	Result<size_t, RemoteError> refused = ReceiveMessageStream<ListFilesResponse>(
		pipe.Client(),
		5,
		[](ListFilesResponse&&) -> Result<> { return CR_MAKE_ERROR("Refused"); });
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::None);
	Result<ListFilesResponse, RemoteError> next = ReceiveMessage<ListFilesResponse>(pipe.Client(), 6);
	CHECK(next.has_value());
	CHECK(pipe.PendingToClient() == 0);
}

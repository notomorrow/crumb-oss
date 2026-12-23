// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "MessageTestHelpers.hpp"

#include <Core/Format.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Protocol/ErrorMessage.hpp>
#include <Crumb/Common/Protocol/HistoryMessages.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/PendingChangeMessages.hpp>
#include <Crumb/Common/Protocol/ResolveMessages.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

using namespace CR;
using namespace CR::Test;

namespace {

PendingChangeRecord MakePending(uint64 number)
{
	PendingChangeRecord record;
	record.Change = PendingChangeId(number);
	record.Workspace = WorkspaceId(5);
	record.WorkspaceName = "ethan-mac-main";
	record.UserName = "ethan";
	record.CreateTime = 1'800'000'000;
	record.OpenedCount = 3;
	record.Description = "Fog in the \xE2\x80\x9C"
						 "forest\xE2\x80\x9D map";

	return record;
}

OpenedRecord MakeEdit(size_t index)
{
	OpenedRecord opened;
	opened.StreamPath = Format("Source/File{}.cpp", index);
	opened.Workspace = WorkspaceId(6);
	opened.WorkspaceName = "sam-pc";
	opened.UserName = "sam";
	opened.Action = EFileAction::Edit;
	opened.BaseChange = ChangeId(1200);
	opened.HeadChange = ChangeId(1204);
	opened.bNeedsResolve = true;
	opened.Type = FileType::Default(EFileTypeBase::Text);

	return opened;
}

FileRecord MakeRevision(size_t index)
{
	FileRecord record;
	record.StreamPath = Format("Source/File{}.cpp", index);
	record.File = FileId(index + 1);
	record.Change = ChangeId(1200 + index);
	record.Action = EFileAction::Edit;
	record.Type = FileType::Default(EFileTypeBase::Text);
	record.ContentId = MakeHash(index);
	record.Size = 100 + index;

	return record;
}

} // namespace

TEST_CASE("Pending change messages round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	CreatePendingChangeRequest create;
	create.CreateKey = UUID(11, 12);
	create.Description = "Fog in the forest map";
	CHECK(RoundTrips(create));
	CHECK(RejectsCutsAndTrailing(create));
	create.Description = "";
	CHECK(RoundTrips(create));

	CreatePendingChangeResponse created;
	created.Change = MakePending(31);
	created.bCreated = true;
	CHECK(RoundTrips(created));
	CHECK(RejectsCutsAndTrailing(created));

	UpdatePendingChangeRequest update;
	update.Change = PendingChangeId(31);
	update.Description = "Fog and rain";
	CHECK(RoundTrips(update));
	CHECK(RejectsCutsAndTrailing(update));

	UpdatePendingChangeResponse updated;
	updated.Change = MakePending(31);
	CHECK(RoundTrips(updated));
	CHECK(RejectsCutsAndTrailing(updated));

	DeletePendingChangeRequest remove;
	remove.Change = PendingChangeId(31);
	CHECK(RoundTrips(remove));
	CHECK(RejectsCutsAndTrailing(remove));

	DeletePendingChangeResponse removed;
	removed.bDeleted = true;
	CHECK(RoundTrips(removed));
	CHECK(RejectsCutsAndTrailing(removed));

	ListPendingChangesRequest list;
	list.bAllWorkspaces = true;
	CHECK(RoundTrips(list));
	CHECK(RejectsCutsAndTrailing(list));

	ListPendingChangesResponse listed;
	PendingChangeRecord default_change = MakePending(0);
	default_change.CreateTime = 0;
	default_change.Description = "";
	listed.Changes.PushBack(default_change);
	listed.Changes.PushBack(MakePending(31));
	listed.Changes.PushBack(MakePending(40));
	CHECK(RoundTrips(listed));
	CHECK(RejectsCutsAndTrailing(listed, 3));

	SUBCASE("Out of bounds")
	{
		CreatePendingChangeRequest no_key;
		no_key.Description = "No key";
		CHECK(IsRefused(no_key));

		CreatePendingChangeRequest long_description = create;
		long_description.Description = MakeText(kMaxWireTextSize + 1, 'd');
		CHECK(IsRefused(long_description));
		long_description.Description = MakeText(kMaxWireTextSize, 'd');
		CHECK(RoundTrips(long_description));

		UpdatePendingChangeRequest update_default = update;
		update_default.Change = kDefaultPendingChange;
		CHECK(IsRefused(update_default));

		DeletePendingChangeRequest delete_default;
		CHECK(IsRefused(delete_default));

		ByteBuffer bad_bool = Encode(list);
		bad_bool.ToByteView()[0] = std::byte(2);
		CHECK_FALSE(DecodeMessage<ListPendingChangesRequest>(bad_bool.ToByteView()).has_value());

		ListPendingChangesResponse too_many;

		for (size_t index = 0; index <= kMaxPendingChangeRecordsPerFrame; ++index)
		{
			too_many.Changes.PushBack(MakePending(index + 1));
		}

		CHECK(IsRefused(too_many));
		too_many.Changes.PopBack();
		CHECK(RoundTrips(too_many));
	}
}

TEST_CASE("Resolve messages round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	ScheduleResolveRequest schedule;

	for (size_t index = 0; index < 3; ++index)
	{
		ScheduleResolveEntry& entry = schedule.Files.EmplaceBack();
		entry.StreamPath = Format("Source/File{}.cpp", index);
		entry.HaveChange = ChangeId(1204);
	}

	CHECK(RoundTrips(schedule));
	CHECK(RejectsCutsAndTrailing(schedule));

	ScheduleResolveResponse scheduled;
	scheduled.Files.PushBack(MakeEdit(0));
	scheduled.Files.PushBack(MakeEdit(2));
	CHECK(RoundTrips(scheduled));
	CHECK(RejectsCutsAndTrailing(scheduled, 3));

	RecordResolveRequest record;
	const EResolveType hows[] = {EResolveType::Merged, EResolveType::Theirs, EResolveType::Yours, EResolveType::Markers, EResolveType::Edited};

	for (size_t index = 0; index < 5; ++index)
	{
		ResolveFileEntry& entry = record.Files.EmplaceBack();
		entry.StreamPath = Format("Source/File{}.cpp", index);
		entry.NewBase = ChangeId(1204);
		entry.How = hows[index];
	}

	CHECK(RoundTrips(record));
	CHECK(RejectsCutsAndTrailing(record));

	RecordResolveResponse recorded;
	OpenedRecord settled = MakeEdit(0);
	settled.BaseChange = ChangeId(1204);
	settled.bNeedsResolve = false;
	recorded.Files.PushBack(settled);
	CHECK(RoundTrips(recorded));
	CHECK(RejectsCutsAndTrailing(recorded, 3));

	SUBCASE("Out of bounds")
	{
		CHECK(IsRefused(ScheduleResolveRequest{}));
		CHECK(IsRefused(RecordResolveRequest{}));

		ScheduleResolveRequest head = schedule;
		head.Files[1].HaveChange = kHeadChange;
		CHECK(IsRefused(head));

		ScheduleResolveRequest pattern = schedule;
		pattern.Files[0].StreamPath = "Source/...";
		CHECK(IsRefused(pattern));

		ScheduleResolveRequest too_many;

		for (size_t index = 0; index <= kMaxOpenedRecordsPerFrame; ++index)
		{
			ScheduleResolveEntry& entry = too_many.Files.EmplaceBack();
			entry.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);
			entry.HaveChange = ChangeId(index);
		}

		CHECK(IsRefused(too_many));
		too_many.Files.PopBack();
		CHECK(RoundTrips(too_many));

		RecordResolveRequest no_base = record;
		no_base.Files[2].NewBase = ChangeId(0);
		CHECK(IsRefused(no_base));
		no_base.Files[2].NewBase = kHeadChange;
		CHECK(IsRefused(no_base));

		RecordResolveRequest bad_how = record;
		bad_how.Files[0].How = static_cast<EResolveType>(9);
		CHECK(IsRefused(bad_how));
		bad_how.Files[0].How = EResolveType::None;
		CHECK(IsRefused(bad_how));

		RecordResolveRequest too_many_resolved;

		for (size_t index = 0; index <= kMaxOpenedRecordsPerFrame; ++index)
		{
			ResolveFileEntry& entry = too_many_resolved.Files.EmplaceBack();
			entry.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);
			entry.NewBase = ChangeId(index + 1);
		}

		CHECK(IsRefused(too_many_resolved));
		too_many_resolved.Files.PopBack();
		CHECK(RoundTrips(too_many_resolved));

		RecordResolveResponse too_many_records;

		for (size_t index = 0; index <= kMaxOpenedRecordsPerFrame; ++index)
		{
			too_many_records.Files.PushBack(MakeEdit(index));
		}

		CHECK(IsRefused(too_many_records));
	}
}

TEST_CASE("ResolveRevisions round trips, refuses cuts and trailing bytes, and answers every query in one frame")
{
	ResolveRevisionsRequest resolve;
	resolve.Stream = "//Game/Main";
	RevisionQuery& at_change = resolve.Queries.EmplaceBack();
	at_change.StreamPath = "Source/Main.cpp";
	at_change.AtChange = ChangeId(1200);
	RevisionQuery& head = resolve.Queries.EmplaceBack();
	head.StreamPath = "Source/Main.cpp";
	RevisionQuery& numbered = resolve.Queries.EmplaceBack();
	numbered.StreamPath = "Content/Maps/Forest.level";
	numbered.Number = 3;
	CHECK(RoundTrips(resolve));
	CHECK(RejectsCutsAndTrailing(resolve));

	ResolveRevisionsResponse resolved;
	resolved.Files.PushBack(MakeRevision(0));
	resolved.Files.PushBack(MakeRevision(1));
	FileRecord absent;
	absent.StreamPath = "Content/Maps/Forest.level";
	absent.Action = EFileAction::Delete;
	resolved.Files.PushBack(absent);
	CHECK(RoundTrips(resolved));
	CHECK(RejectsCutsAndTrailing(resolved, 3));

	SUBCASE("Out of bounds")
	{
		ResolveRevisionsRequest no_stream = resolve;
		no_stream.Stream = "";
		CHECK(IsRefused(no_stream));

		ResolveRevisionsRequest none;
		none.Stream = "//Game/Main";
		CHECK(IsRefused(none));

		ResolveRevisionsRequest both = resolve;
		both.Queries[2].AtChange = ChangeId(1200);
		CHECK(IsRefused(both));

		ResolveRevisionsRequest pattern = resolve;
		pattern.Queries[0].StreamPath = "Source/*.cpp";
		CHECK(IsRefused(pattern));

		ResolveRevisionsRequest too_many;
		too_many.Stream = "//Game/Main";

		for (size_t index = 0; index <= kMaxRevisionQueriesPerRequest; ++index)
		{
			RevisionQuery& query = too_many.Queries.EmplaceBack();
			query.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);
			query.AtChange = ChangeId(index);
		}

		CHECK(IsRefused(too_many));
		too_many.Queries.PopBack();
		CHECK(RoundTrips(too_many));

		ResolveRevisionsResponse too_many_files;
		FileRecord longest = MakeRevision(0);
		longest.StreamPath = MakeLongStreamPath(kMaxDepotPathSize);

		for (size_t index = 0; index <= kMaxRevisionQueriesPerRequest; ++index)
		{
			too_many_files.Files.PushBack(longest);
		}

		CHECK(IsRefused(too_many_files));
		too_many_files.Files.PopBack();
		CHECK(Encode(too_many_files).Size() <= kMaxFramePayload);
		CHECK(RoundTrips(too_many_files));
	}
}

TEST_CASE("Logout round trips and refuses cuts, trailing bytes and an over-long token")
{
	LogoutRequest logout;
	CHECK(RoundTrips(logout));
	logout.Token = MakeText(64, 't');
	CHECK(RoundTrips(logout));
	CHECK(RejectsCutsAndTrailing(logout));

	LogoutResponse logged_out;
	logged_out.bRevoked = true;
	CHECK(RoundTrips(logged_out));
	CHECK(RejectsCutsAndTrailing(logged_out));

	LogoutRequest long_token;
	long_token.Token = MakeText(kMaxWireSecretSize + 1, 't');
	CHECK(IsRefused(long_token));

	ByteBuffer bad_bool = Encode(logged_out);
	bad_bool.ToByteView()[0] = std::byte(2);
	CHECK_FALSE(DecodeMessage<LogoutResponse>(bad_bool.ToByteView()).has_value());
}

TEST_CASE("An Error frame carries the paths it names to the RemoteError, cut at kMaxErrorPaths")
{
	ErrorMessage error;
	error.Code = EErrorCode::NeedsResolve;
	error.Message = "Resolve first";
	error.Paths.PushBack("Source/Main.cpp");
	error.Paths.PushBack("Content/Maps/Caf\xC3\xA9.level");
	CHECK(RoundTrips(error));
	CHECK(RejectsCutsAndTrailing(error));

	ErrorMessage too_many;
	too_many.Message = "Too many";

	for (size_t index = 0; index <= kMaxErrorPaths; ++index)
	{
		too_many.Paths.PushBack(Format("F{}.txt", index));
	}

	CHECK(IsRefused(too_many));

	ErrorMessage long_path;
	long_path.Paths.PushBack(MakeText(kMaxDepotPathSize + 1, 'p'));
	CHECK(IsRefused(long_path));

	MemoryFramePipe pipe;
	Array<String> paths;

	for (size_t index = 0; index < kMaxErrorPaths + 10; ++index)
	{
		paths.PushBack(Format("Source/File{}.cpp", index));
	}

	REQUIRE(SendError(
				pipe.Server(),
				7,
				EMessageType::BeginSubmit,
				EErrorCode::OutOfDate,
				"Out of date",
				Span<const String>(paths.Data(), paths.Size()))
	            .has_value());
	Result<RecordResolveResponse, RemoteError> failed = ReceiveMessage<RecordResolveResponse>(pipe.Client(), 7);
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Code() == EErrorCode::OutOfDate);
	CHECK(failed.error().Message() == "Out of date");
	REQUIRE(failed.error().Paths().Size() == kMaxErrorPaths);
	CHECK(failed.error().Paths()[0] == "Source/File0.cpp");
	CHECK(failed.error().Paths()[kMaxErrorPaths - 1] == paths[kMaxErrorPaths - 1]);

	REQUIRE(SendError(pipe.Server(), 8, EMessageType::LockFiles, EErrorCode::LockedByOther, "Held by sam").has_value());
	Result<RecordResolveResponse, RemoteError> no_paths = ReceiveMessage<RecordResolveResponse>(pipe.Client(), 8);
	REQUIRE_FALSE(no_paths.has_value());
	CHECK(no_paths.error().Paths().IsEmpty());

	Array<String> one_path;
	one_path.PushBack("A.txt");
	const RemoteError local = RemoteError(EErrorCode::NeedsResolve, "Resolve").WithPaths(std::move(one_path));
	CHECK(local.Paths().Size() == 1);
}

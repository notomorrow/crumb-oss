// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "MessageTestHelpers.hpp"

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/ShelfMessages.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <utility>

using namespace CR;
using namespace CR::Test;

namespace {

template <typename T>
T RoundTrip(const T& message)
{
	CHECK(RoundTrips(message));
	const ByteBuffer encoded = Encode(message);
	Result<T> decoded = DecodeMessage<T>(encoded.ToByteView());
	REQUIRE(decoded.has_value());

	return std::move(*decoded);
}

SubmitFile MakeShelveFile(size_t index, size_t chunk_count)
{
	SubmitFile file;
	file.Record.StreamPath = Format("Content/Maps/Level{}.umap", index);
	file.Record.Action = EFileAction::Edit;
	file.Record.BaseChange = ChangeId(10);
	file.Record.Type = FileType::Default(EFileTypeBase::Binary);
	file.Record.ContentId = MakeHash(index * 11 + 5);

	for (size_t chunk_index = 0; chunk_index < chunk_count; ++chunk_index)
	{
		ContentChunk chunk;
		chunk.Hash = chunk_count == 1 ? file.Record.ContentId : MakeHash(index * 100'003 + chunk_index);
		chunk.Offset = file.Record.Size;
		chunk.Size = chunk_count == 1 ? 512 : 1024 * 1024;
		file.Record.Size += chunk.Size;
		file.Chunks.PushBack(chunk);
	}

	file.Record.ChunkCount = static_cast<uint32>(chunk_count);

	return file;
}

} // namespace

TEST_CASE("ShelfMessages: ShelveFiles streams multiple frames and reassembles identically")
{
	ShelvePlan plan;
	plan.Change = PendingChangeId(31);
	plan.Files.PushBack(MakeShelveFile(0, kMaxChunkEntriesPerFrame + 5));
	plan.Files.PushBack(MakeShelveFile(1, 1));

	SubmitFile removed;
	removed.Record.StreamPath = "Content/Old.txt";
	removed.Record.Action = EFileAction::Delete;
	removed.Record.BaseChange = ChangeId(8);
	removed.Record.Type = FileType::Default(EFileTypeBase::Text);
	plan.Files.PushBack(std::move(removed));

	MemoryFramePipe pipe;
	REQUIRE(SendShelveFiles(pipe.Client(), 42, plan).has_value());

	Result<Frame> first = ReadFrame(pipe.Server());
	REQUIRE(first.has_value());
	CHECK(first->Header.Type == EMessageType::ShelveFiles);
	CHECK(first->Header.RequestId == 42);
	CHECK(HasAnyFlag(first->Header.Flags, EFrameFlags::More));

	Result<ShelvePlan> received = ReceiveShelveFiles(pipe.Server(), *first);
	REQUIRE(received.has_value());
	CHECK(*received == plan);
}

TEST_CASE("ShelfMessages: ShelveFilesResponse streams missing chunks and stored metadata")
{
	MemoryFramePipe pipe;
	Array<ContentHash> missing;
	missing.PushBack(MakeHash(1));
	missing.PushBack(MakeHash(2));
	REQUIRE(SendShelveFilesResponse(pipe.Server(), 7, false, PendingChangeId(12), 0, 0, 0, missing).has_value());

	Result<ShelveFilesResult, RemoteError> ans = ReceiveShelveFilesResponse(pipe.Client(), 7);
	REQUIRE(ans.has_value());
	CHECK(!ans->bStored);
	CHECK(ans->Change == PendingChangeId(12));
	CHECK(ans->Missing == missing);

	REQUIRE(SendShelveFilesResponse(pipe.Server(), 8, true, PendingChangeId(12), 1700000000, 3, 4096, {}).has_value());
	Result<ShelveFilesResult, RemoteError> stored = ReceiveShelveFilesResponse(pipe.Client(), 8);
	REQUIRE(stored.has_value());
	CHECK(stored->bStored);
	CHECK(stored->Change == PendingChangeId(12));
	CHECK(stored->Time == 1700000000);
	CHECK(stored->FileCount == 3);
	CHECK(stored->TotalBytes == 4096);
	CHECK(stored->Missing.IsEmpty());
}

TEST_CASE("ShelfMessages: ListShelves, DescribeShelf, DeleteShelf, UnshelveFiles and SubmitShelf round-trip")
{
	SUBCASE("ListShelves")
	{
		ListShelvesRequest req;
		req.UserName = "alice";
		req.Stream = "//Game/Main";
		req.DescriptionLimit = 200;
		ListShelvesRequest out_req = RoundTrip(req);
		CHECK(out_req.UserName == req.UserName);
		CHECK(out_req.Stream == req.Stream);
		CHECK(out_req.DescriptionLimit == req.DescriptionLimit);

		ListShelvesResponse resp;
		ShelfRecord& shelf = resp.Shelves.EmplaceBack();
		shelf.Change = PendingChangeId(31);
		shelf.Owner = UserId(2);
		shelf.OwnerName = "alice";
		shelf.WorkspaceName = "alice-pc";
		shelf.Stream = "//Game/Main";
		shelf.Time = 1700000123;
		shelf.FileCount = 2;
		shelf.TotalBytes = 8192;
		shelf.Description = "Work in progress";
		ListShelvesResponse out_resp = RoundTrip(resp);
		CHECK(out_resp.Shelves == resp.Shelves);
	}

	SUBCASE("DescribeShelf")
	{
		DescribeShelfRequest req;
		req.Change = PendingChangeId(31);
		req.Patterns.PushBack(String("Source/..."));
		DescribeShelfRequest out_req = RoundTrip(req);
		CHECK(out_req.Change == req.Change);
		CHECK(out_req.Patterns == req.Patterns);

		DescribeShelfResponse resp;
		resp.Shelf.Change = PendingChangeId(31);
		resp.Shelf.Stream = "//Game/Main";
		ShelvedFileRecord& file = resp.Files.EmplaceBack();
		file.StreamPath = "Source/New.cpp";
		file.Action = EFileAction::MoveAdd;
		file.BaseChange = ChangeId(5);
		file.Type = FileType::Default(EFileTypeBase::Text);
		file.ContentId = MakeHash(9);
		file.Size = 321;
		file.MoveSource = "Source/Old.cpp";
		DescribeShelfResponse out_resp = RoundTrip(resp);
		CHECK(out_resp.Shelf == resp.Shelf);
		CHECK(out_resp.Files == resp.Files);
	}

	SUBCASE("DeleteShelf")
	{
		DeleteShelfRequest req;
		req.Change = PendingChangeId(31);
		req.Patterns.PushBack(String("Source/A.cpp"));
		DeleteShelfRequest out_req = RoundTrip(req);
		CHECK(out_req.Change == req.Change);
		CHECK(out_req.Patterns == req.Patterns);

		DeleteShelfResponse resp;
		resp.bDeleted = true;
		resp.FilesRemoved = 1;
		resp.FilesRemaining = 2;
		DeleteShelfResponse out_resp = RoundTrip(resp);
		CHECK(out_resp.bDeleted == resp.bDeleted);
		CHECK(out_resp.FilesRemoved == resp.FilesRemoved);
		CHECK(out_resp.FilesRemaining == resp.FilesRemaining);
	}

	SUBCASE("UnshelveFiles")
	{
		UnshelveFilesRequest req;
		req.ShelfChange = PendingChangeId(31);
		req.TargetChange = PendingChangeId(40);
		req.bForce = true;
		req.Files.PushBack(UnshelveFileEntry{String("Source/A.cpp"), ChangeId(12)});
		UnshelveFilesRequest out_req = RoundTrip(req);
		CHECK(out_req.ShelfChange == req.ShelfChange);
		CHECK(out_req.TargetChange == req.TargetChange);
		CHECK(out_req.bForce == req.bForce);
		CHECK(out_req.Files == req.Files);

		UnshelveFilesResponse resp;
		UnshelveFileResult& item = resp.Files.EmplaceBack();
		item.Opened.StreamPath = "Source/A.cpp";
		item.Opened.Action = EFileAction::Edit;
		item.Opened.BaseChange = ChangeId(10);
		item.Opened.Refusal = EErrorCode::OutOfDate;
		item.Outcome = EUnshelveOutcome::Refused;
		item.TargetBase = ChangeId(12);
		item.ContentId = MakeHash(4);
		item.Size = 777;
		item.ChangesBetween.PushBack(ChangeId(11));
		item.ChangesBetween.PushBack(ChangeId(12));
		item.RefusalDetail = "exclusive file has newer revisions";
		UnshelveFilesResponse out_resp = RoundTrip(resp);
		CHECK(out_resp.Files == resp.Files);
	}

	SUBCASE("SubmitShelf")
	{
		SubmitShelfRequest req;
		req.SubmitKey = UUID(0x1234, 0x5678);
		req.Change = PendingChangeId(31);
		req.Description = "Submitted by CI";
		SubmitShelfRequest out_req = RoundTrip(req);
		CHECK(out_req.SubmitKey == req.SubmitKey);
		CHECK(out_req.Change == req.Change);
		CHECK(out_req.Description == req.Description);

		SubmitShelfResponse resp;
		resp.Change = ChangeId(99);
		resp.Time = 1700000999;
		resp.bAlreadyCommitted = true;
		SubmitShelfResponse out_resp = RoundTrip(resp);
		CHECK(out_resp.Change == resp.Change);
		CHECK(out_resp.Time == resp.Time);
		CHECK(out_resp.bAlreadyCommitted == resp.bAlreadyCommitted);
	}
}

TEST_CASE("ShelfMessages: invalid fields are refused on decode")
{
	{
		DescribeShelfRequest bad;
		bad.Change = kDefaultPendingChange;
		CHECK(IsRefused(bad));
	}
	{
		DeleteShelfRequest bad;
		bad.Change = kDefaultPendingChange;
		CHECK(IsRefused(bad));
	}
	{
		UnshelveFilesRequest bad;
		bad.ShelfChange = PendingChangeId(5);
		CHECK(IsRefused(bad));
	}
	{
		SubmitShelfRequest bad;
		bad.SubmitKey = UUID::Invalid();
		bad.Change = PendingChangeId(5);
		CHECK(IsRefused(bad));
	}
}

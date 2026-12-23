// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "MessageTestHelpers.hpp"

#include <Core/Format.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>

#include <utility>

using namespace CR;
using namespace CR::Test;

namespace {


SubmitFile MakeSubmitFile(size_t index, size_t chunk_count)
{
	SubmitFile file;
	file.Record.StreamPath = Format("Content/Bake/Asset{}.pak", index);
	file.Record.Action = EFileAction::Add;
	file.Record.Type = FileType::Default(EFileTypeBase::Binary);
	file.Record.ContentId = MakeHash(index * 7 + 3);

	for (size_t chunk_index = 0; chunk_index < chunk_count; ++chunk_index)
	{
		ContentChunk chunk;
		chunk.Hash = chunk_count == 1 ? file.Record.ContentId : MakeHash(index * 1'000'003 + chunk_index);
		chunk.Offset = file.Record.Size;
		chunk.Size = chunk_count == 1 ? 1234 : 1024 * 1024;
		file.Record.Size += chunk.Size;
		file.Chunks.PushBack(chunk);
	}

	file.Record.ChunkCount = static_cast<uint32>(chunk_count);

	return file;
}

SubmitPlan MakePlan(size_t large_files, size_t chunks_per_large, size_t small_files)
{
	SubmitPlan plan;
	plan.SubmitKey = UUID(0x1111, 0x2222);
	plan.Change = kDefaultPendingChange;
	plan.Description = "Bake the forest map\n\nWith \xE2\x80\x9Cnew\xE2\x80\x9D lighting.";

	for (size_t index = 0; index < large_files; ++index)
	{
		plan.Files.PushBack(MakeSubmitFile(index, chunks_per_large));

		for (size_t small = 0; small < small_files / (large_files == 0 ? 1 : large_files); ++small)
		{
			plan.Files.PushBack(MakeSubmitFile(100'000 + index * 10'000 + small, 1));
		}
	}

	SubmitFile removed;
	removed.Record.StreamPath = "Content/Old/Gone.pak";
	removed.Record.Action = EFileAction::Delete;
	removed.Record.BaseChange = ChangeId(1100);
	removed.Record.Type = FileType::Default(EFileTypeBase::Binary);
	plan.Files.PushBack(removed);

	return plan;
}



size_t CountBeginSubmitFrames(MemoryFramePipe& pipe, uint64 request_id, Array<Frame>& out_frames)
{
	for (;;)
	{
		Result<Frame> frame = ReadFrame(pipe.Server());
		CHECK(frame.has_value());

		if (!frame)
		{
			return 0;
		}

		CHECK(frame->Header.RequestId == request_id);
		CHECK(frame->Header.Type == EMessageType::BeginSubmit);
		CHECK(frame->Payload.Size() <= kMaxFramePayload);
		const bool more = HasAnyFlag(frame->Header.Flags, EFrameFlags::More);
		out_frames.PushBack(std::move(*frame));

		if (!more)
		{
			return out_frames.Size();
		}
	}
}

BeginSubmitRequest MakeFrame(const SubmitPlan& plan, size_t total_chunks)
{
	BeginSubmitRequest frame;
	frame.SubmitKey = plan.SubmitKey;
	frame.Change = plan.Change;
	frame.TotalFiles = static_cast<uint32>(plan.Files.Size());
	frame.TotalChunks = static_cast<uint32>(total_chunks);

	return frame;
}

} // namespace

TEST_CASE("A BeginSubmit of 50,000 chunk entries streams over several frames and gathers back whole")
{
	const SubmitPlan plan = MakePlan(4, 12'000, 2000);
	size_t total_chunks = 0;

	for (const SubmitFile& file : plan.Files)
	{
		total_chunks += file.Chunks.Size();
	}

	REQUIRE(total_chunks == 50'000);
	REQUIRE(plan.Files.Size() == 2005);

	MemoryFramePipe pipe;
	REQUIRE(SendBeginSubmit(pipe.Client(), 21, plan).has_value());

	Array<Frame> frames;
	const size_t frame_count = CountBeginSubmitFrames(pipe, 21, frames);
	CHECK(frame_count >= 8);
	CHECK(pipe.PendingToServer() == 0);

	BeginSubmitAssembler assembler;

	for (const Frame& frame : frames)
	{
		Result<BeginSubmitRequest> request = DecodeMessage<BeginSubmitRequest>(frame.Payload.ToByteView());
		REQUIRE(request.has_value());
		CHECK(request->Files.Size() <= kMaxSubmitFilesPerFrame);
		CHECK(request->Chunks.Size() <= kMaxChunkEntriesPerFrame);
		CHECK(request->TotalChunks == 50'000);
		REQUIRE(assembler.Add(std::move(*request), HasAnyFlag(frame.Header.Flags, EFrameFlags::More)).has_value());
	}

	CHECK(assembler.IsComplete());
	Result<SubmitPlan> gathered = assembler.Finish();
	REQUIRE(gathered.has_value());
	CHECK(*gathered == plan);

	REQUIRE(SendBeginSubmit(pipe.Client(), 22, plan).has_value());
	Result<Frame> first = ReadFrame(pipe.Server());
	REQUIRE(first.has_value());
	Result<SubmitPlan> received = ReceiveBeginSubmit(pipe.Server(), *first);
	REQUIRE(received.has_value());
	CHECK(*received == plan);
	CHECK(pipe.PendingToServer() == 0);

	Array<ContentHash> missing;

	for (uint64 index = 0; index < 150'000; ++index)
	{
		missing.PushBack(MakeHash(index));
	}

	REQUIRE(SendBeginSubmitResponse(pipe.Server(), 22, ChangeId(0), missing).has_value());
	Result<BeginSubmitResult, RemoteError> answer = ReceiveBeginSubmitResponse(pipe.Client(), 22);
	REQUIRE(answer.has_value());
	CHECK(answer->Submitted == ChangeId(0));
	CHECK(answer->Missing == missing);
	CHECK(pipe.PendingToClient() == 0);
}

TEST_CASE("A small BeginSubmit is one frame, and its answer one frame even with nothing missing")
{
	SubmitPlan plan;
	plan.SubmitKey = UUID(5, 6);
	plan.Description = "Add the readme";
	plan.Files.PushBack(MakeSubmitFile(1, 1));
	plan.Files.Back().Record.StreamPath = "README.md";

	SubmitFile empty;
	empty.Record.StreamPath = "Empty.txt";
	empty.Record.Type = FileType::Default(EFileTypeBase::Text);
	empty.Record.ContentId = MakeHash(42);
	empty.Chunks.PushBack(ContentChunk{MakeHash(42), 0, 0});
	plan.Files.PushBack(empty);

	MemoryFramePipe pipe;
	REQUIRE(SendBeginSubmit(pipe.Client(), 1, plan).has_value());
	Result<Frame> frame = ReadFrame(pipe.Server());
	REQUIRE(frame.has_value());
	CHECK_FALSE(HasAnyFlag(frame->Header.Flags, EFrameFlags::More));
	Result<SubmitPlan> received = ReceiveBeginSubmit(pipe.Server(), *frame);
	REQUIRE(received.has_value());
	CHECK(received->Files.Size() == 2);
	CHECK(received->Files[0].Record.ChunkCount == 1);
	CHECK(received->Files[1].Record.Size == 0);

	REQUIRE(SendBeginSubmitResponse(pipe.Server(), 1, ChangeId(1205), {}).has_value());
	Result<Frame> answer_frame = ReadFrame(pipe.Client());
	REQUIRE(answer_frame.has_value());
	CHECK(answer_frame->Header.Flags == EFrameFlags::None);
	Result<BeginSubmitResponse> answer = DecodeMessage<BeginSubmitResponse>(answer_frame->Payload.ToByteView());
	REQUIRE(answer.has_value());
	CHECK(answer->Submitted == ChangeId(1205));
	CHECK(answer->Missing.IsEmpty());

	SubmitPlan nothing;
	nothing.SubmitKey = UUID(1, 1);
	nothing.Description = "Nothing";
	CHECK_FALSE(SendBeginSubmit(pipe.Client(), 2, nothing).has_value());
	CHECK(pipe.PendingToServer() == 0);
}

TEST_CASE("BeginSubmit and CommitSubmit frames round trip and refuse cuts, trailing bytes and fields out of bounds")
{
	const SubmitPlan plan = MakePlan(1, 3, 2);
	BeginSubmitRequest frame = MakeFrame(plan, 5);
	frame.Description = plan.Description;

	for (const SubmitFile& file : plan.Files)
	{
		frame.Files.PushBack(file.Record);

		for (const ContentChunk& chunk : file.Chunks)
		{
			frame.Chunks.PushBack(chunk);
		}
	}

	CHECK(RoundTrips(frame));
	CHECK(RejectsCutsAndTrailing(frame));

	BeginSubmitResponse response;
	response.Missing.PushBack(MakeHash(1));
	CHECK(RoundTrips(response));
	CHECK(RejectsCutsAndTrailing(response));

	CommitSubmitRequest commit;
	commit.SubmitKey = plan.SubmitKey;
	commit.Change = PendingChangeId(31);
	CHECK(RoundTrips(commit));
	CHECK(RejectsCutsAndTrailing(commit));

	CommitSubmitResponse committed;
	committed.Change = ChangeId(1205);
	committed.Time = 1'800'000'000;
	committed.bAlreadyCommitted = true;
	CHECK(RoundTrips(committed));
	CHECK(RejectsCutsAndTrailing(committed));

	CommitSubmitRequest no_key;
	CHECK(IsRefused(no_key));

	BeginSubmitRequest keyless = frame;
	keyless.SubmitKey = UUID::Invalid();
	CHECK(IsRefused(keyless));

	BeginSubmitRequest no_files = frame;
	no_files.TotalFiles = 0;
	CHECK(IsRefused(no_files));

	BeginSubmitRequest too_many_total = frame;
	too_many_total.TotalChunks = static_cast<uint32>(kMaxSubmitChunks + 1);
	CHECK(IsRefused(too_many_total));

	BeginSubmitRequest too_many_files = frame;
	too_many_files.Files.Clear();

	for (size_t index = 0; index <= kMaxSubmitFilesPerFrame; ++index)
	{
		too_many_files.Files.PushBack(MakeSubmitFile(index, 1).Record);
	}

	CHECK(IsRefused(too_many_files));

	BeginSubmitRequest too_many_chunks = frame;
	too_many_chunks.Chunks.Clear();

	for (size_t index = 0; index <= kMaxChunkEntriesPerFrame; ++index)
	{
		too_many_chunks.Chunks.PushBack(ContentChunk{MakeHash(index), 0, 1});
	}

	CHECK(IsRefused(too_many_chunks));

	BeginSubmitRequest long_description = frame;
	long_description.Description = MakeText(kMaxWireTextSize + 1, 'd');
	CHECK(IsRefused(long_description));

	BeginSubmitRequest bad_path = frame;
	bad_path.Files[0].StreamPath = "Content/Bake/Asset?.pak";
	CHECK(IsRefused(bad_path));

	BeginSubmitRequest big_chunk = frame;
	big_chunk.Chunks[0].Size = 8 * 1024 * 1024;
	CHECK(IsRefused(big_chunk));

	BeginSubmitResponse too_many_missing;

	for (uint64 index = 0; index <= kMaxHashesPerFrame; ++index)
	{
		too_many_missing.Missing.PushBack(MakeHash(index));
	}

	CHECK(IsRefused(too_many_missing));
}

TEST_CASE("The BeginSubmit assembler refuses frames that disagree, overrun, end early or don't add up")
{
	const SubmitPlan plan = MakePlan(1, 3, 1);
	REQUIRE(plan.Files.Size() == 3);

	const auto whole_frame = [&plan]() {
		BeginSubmitRequest frame = MakeFrame(plan, 4);
		frame.Description = plan.Description;

		for (const SubmitFile& file : plan.Files)
		{
			frame.Files.PushBack(file.Record);

			for (const ContentChunk& chunk : file.Chunks)
			{
				frame.Chunks.PushBack(chunk);
			}
		}

		return frame;
	};

	{
		BeginSubmitAssembler assembler;
		REQUIRE(assembler.Add(whole_frame(), false).has_value());
		Result<SubmitPlan> gathered = assembler.Finish();
		REQUIRE(gathered.has_value());
		CHECK(*gathered == plan);
		CHECK_FALSE(assembler.Add(whole_frame(), false).has_value());
	}

	SUBCASE("Split across frames, files before their chunks")
	{
		BeginSubmitRequest first = MakeFrame(plan, 4);
		first.Description = plan.Description;
		first.Files.PushBack(plan.Files[0].Record);
		first.Chunks.PushBack(plan.Files[0].Chunks[0]);
		BeginSubmitRequest second = MakeFrame(plan, 4);
		second.Chunks.PushBack(plan.Files[0].Chunks[1]);
		second.Chunks.PushBack(plan.Files[0].Chunks[2]);
		second.Files.PushBack(plan.Files[1].Record);
		second.Files.PushBack(plan.Files[2].Record);
		second.Chunks.PushBack(plan.Files[1].Chunks[0]);

		BeginSubmitAssembler assembler;
		REQUIRE(assembler.Add(std::move(first), true).has_value());
		CHECK_FALSE(assembler.IsComplete());
		CHECK_FALSE(assembler.Finish().has_value());
		REQUIRE(assembler.Add(std::move(second), false).has_value());
		Result<SubmitPlan> gathered = assembler.Finish();
		REQUIRE(gathered.has_value());
		CHECK(*gathered == plan);
	}

	SUBCASE("A later frame with another key, a description, or nothing")
	{
		BeginSubmitRequest first = MakeFrame(plan, 4);
		first.Description = plan.Description;
		first.Files.PushBack(plan.Files[0].Record);

		BeginSubmitRequest other_key = MakeFrame(plan, 4);
		other_key.SubmitKey = UUID(9, 9);
		BeginSubmitAssembler key_assembler;
		REQUIRE(key_assembler.Add(BeginSubmitRequest(first), true).has_value());
		CHECK_FALSE(key_assembler.Add(std::move(other_key), true).has_value());

		BeginSubmitRequest described = MakeFrame(plan, 4);
		described.Description = "Again";
		described.Chunks.PushBack(plan.Files[0].Chunks[0]);
		BeginSubmitAssembler description_assembler;
		REQUIRE(description_assembler.Add(BeginSubmitRequest(first), true).has_value());
		CHECK_FALSE(description_assembler.Add(std::move(described), true).has_value());

		BeginSubmitAssembler empty_assembler;
		REQUIRE(empty_assembler.Add(BeginSubmitRequest(first), true).has_value());
		CHECK_FALSE(empty_assembler.Add(MakeFrame(plan, 4), true).has_value());

		BeginSubmitAssembler total_assembler;
		REQUIRE(total_assembler.Add(BeginSubmitRequest(first), true).has_value());
		CHECK_FALSE(total_assembler.Add(MakeFrame(plan, 5), true).has_value());
	}

	SUBCASE("No description")
	{
		BeginSubmitRequest frame = whole_frame();
		frame.Description.Clear();
		BeginSubmitAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(frame), false).has_value());
	}

	SUBCASE("Ends with files or chunks short of its totals")
	{
		BeginSubmitRequest frame = whole_frame();
		frame.TotalFiles = 4;
		BeginSubmitAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(frame), false).has_value());

		BeginSubmitRequest short_chunks = whole_frame();
		short_chunks.TotalChunks = 5;
		BeginSubmitAssembler chunk_assembler;
		CHECK_FALSE(chunk_assembler.Add(std::move(short_chunks), false).has_value());
	}

	SUBCASE("More files or chunks than its totals")
	{
		BeginSubmitRequest frame = whole_frame();
		frame.TotalFiles = 2;
		BeginSubmitAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(frame), false).has_value());

		BeginSubmitRequest chunks = whole_frame();
		chunks.TotalChunks = 3;
		BeginSubmitAssembler chunk_assembler;
		CHECK_FALSE(chunk_assembler.Add(std::move(chunks), false).has_value());
	}

	SUBCASE("A chunk of a file not yet sent")
	{
		BeginSubmitRequest first = MakeFrame(plan, 4);
		first.Description = plan.Description;
		first.Files.PushBack(plan.Files[0].Record);

		for (const ContentChunk& chunk : plan.Files[0].Chunks)
		{
			first.Chunks.PushBack(chunk);
		}

		first.Chunks.PushBack(plan.Files[1].Chunks[0]);
		BeginSubmitAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(first), true).has_value());
	}

	SUBCASE("Chunks that don't add up to the size, or one chunk whose hash isn't the content id")
	{
		BeginSubmitRequest sized = whole_frame();
		sized.Files[0].Size += 1;
		BeginSubmitAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(sized), false).has_value());

		BeginSubmitRequest hashed = whole_frame();
		hashed.Files[1].ContentId = MakeHash(12345);
		BeginSubmitAssembler hash_assembler;
		CHECK_FALSE(hash_assembler.Add(std::move(hashed), false).has_value());

		BeginSubmitRequest empty_chunk = whole_frame();
		empty_chunk.Files[0].Size -= empty_chunk.Chunks[1].Size;
		empty_chunk.Chunks[1].Size = 0;
		BeginSubmitAssembler empty_assembler;
		CHECK_FALSE(empty_assembler.Add(std::move(empty_chunk), false).has_value());
	}

	SUBCASE("A delete with chunks or content, and an add without chunks")
	{
		BeginSubmitRequest delete_with_content = whole_frame();
		delete_with_content.Files[2].Size = 5;
		BeginSubmitAssembler assembler;
		CHECK_FALSE(assembler.Add(std::move(delete_with_content), false).has_value());

		BeginSubmitRequest delete_with_chunks = whole_frame();
		delete_with_chunks.Files[2].ChunkCount = 1;
		delete_with_chunks.TotalChunks = 5;
		delete_with_chunks.Chunks.PushBack(ContentChunk{MakeHash(1), 0, 1});
		BeginSubmitAssembler chunk_assembler;
		CHECK_FALSE(chunk_assembler.Add(std::move(delete_with_chunks), false).has_value());

		BeginSubmitRequest add_without = whole_frame();
		add_without.Files[1].ChunkCount = 0;
		BeginSubmitAssembler add_assembler;
		CHECK_FALSE(add_assembler.Add(std::move(add_without), false).has_value());
	}
}

TEST_CASE("ReceiveBeginSubmit refuses a frame of another request in the middle of the stream")
{
	const SubmitPlan plan = MakePlan(2, 20'000, 0);
	MemoryFramePipe pipe;
	REQUIRE(SendBeginSubmit(pipe.Client(), 7, plan).has_value());

	Array<Frame> frames;
	REQUIRE(CountBeginSubmitFrames(pipe, 7, frames) >= 3);
	REQUIRE(WriteFrame(
				pipe.Client(),
				EMessageType::BeginSubmit,
				EFrameFlags::More,
				8,
				frames[1].Payload.ToByteView())
	            .has_value());
	Result<SubmitPlan> received = ReceiveBeginSubmit(pipe.Server(), frames[0]);
	REQUIRE_FALSE(received.has_value());
	CHECK(received.error().Message().Contains("request 8"));

	REQUIRE(WriteFrame(pipe.Client(), EMessageType::BeginSubmit, EFrameFlags::None, 7, frames[1].Payload.ToByteView())
	            .has_value());
	Result<SubmitPlan> cut_short = ReceiveBeginSubmit(pipe.Server(), frames[0]);
	CHECK_FALSE(cut_short.has_value());

	Result<SubmitPlan> lost = ReceiveBeginSubmit(pipe.Server(), frames[0]);
	CHECK_FALSE(lost.has_value());
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/SubmitMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/ContentMessages.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

#include <algorithm>
#include <utility>

namespace CR {

namespace {

constexpr size_t kBeginSubmitHeadWireSize = 16 + 8 + 4 + 4 + 4 + 4 + 4;

static_assert(
	kBeginSubmitHeadWireSize + 4 + kMaxWireTextSize + kMaxSubmitFilesPerFrame * SubmitFileRecord::kMaxWireSize + kMaxChunkEntriesPerFrame * kChunkEntryWireSize <=
		kMaxFramePayload,
	"A BeginSubmit frame with the most files and chunks at their largest must fit");

Result<> CheckPlanCounts(const SubmitPlan& plan, size_t& out_chunks)
{
	out_chunks = 0;

	if (plan.Files.IsEmpty() || plan.Files.Size() > kMaxSubmitFiles)
	{
		return CR_MAKE_ERROR("A submit holds {} files, which isn't 1 to {}", plan.Files.Size(), kMaxSubmitFiles);
	}

	for (const SubmitFile& file : plan.Files)
	{
		out_chunks += file.Chunks.Size();
	}

	if (out_chunks > kMaxSubmitChunks)
	{
		return CR_MAKE_ERROR("A submit holds {} chunks, more than the {} allowed", out_chunks, kMaxSubmitChunks);
	}

	return {};
}

} // namespace

void WriteWire(ByteWriter& writer, const SubmitFileRecord& record)
{
	writer.WriteString(record.StreamPath.View());
	writer.Write(record.Action);
	writer.Write(record.BaseChange);
	WriteWire(writer, record.Type);
	WriteWire(writer, record.ContentId);
	writer.Write(record.Size);
	writer.Write(record.ChunkCount);
	writer.WriteString(record.MoveSource.View());
}

Result<> ReadWire(MemoryByteReader& reader, SubmitFileRecord& out_record, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_record.StreamPath, field));
	CR_TRY(ReadWireEnum(reader, out_record.Action, "a file's action"));
	CR_TRY(ReadWire(reader, out_record.BaseChange, "a file's base change"));
	CR_TRY(ReadWire(reader, out_record.Type, "a file's type"));
	CR_TRY(ReadWire(reader, out_record.ContentId, "a file's content id"));
	CR_TRY(ReadWire(reader, out_record.Size, "a file's size"));
	CR_TRY(ReadWire(reader, out_record.ChunkCount, "a file's chunk count"));
	CR_TRY(ReadWireOptionalStreamPath(reader, out_record.MoveSource, "a file's move source"));

	if ((out_record.Action == EFileAction::MoveAdd) == out_record.MoveSource.IsEmpty())
	{
		return CR_MAKE_ERROR(
			"The file {} is submitted for {} {} a move source",
			out_record.StreamPath,
			out_record.Action,
			out_record.MoveSource.IsEmpty() ? "without" : "with");
	}

	if (out_record.MoveSource == out_record.StreamPath)
	{
		return CR_MAKE_ERROR("The file {} is submitted as moving from itself", out_record.StreamPath);
	}

	return {};
}

void BeginSubmitRequest::Write(ByteWriter& writer) const
{
	WriteWire(writer, SubmitKey);
	writer.Write(Change);
	writer.Write(TotalFiles);
	writer.Write(TotalChunks);
	writer.WriteString(Description.View());
	WriteWireRecords(writer, Files);
	WriteWireChunkEntries(writer, Chunks);
}

Result<> BeginSubmitRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, SubmitKey, "the submit key"));
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWire(reader, TotalFiles, "the total file count"));
	CR_TRY(ReadWire(reader, TotalChunks, "the total chunk count"));
	CR_TRY(ReadWireString(reader, Description, kMaxWireTextSize, "the description"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxSubmitFilesPerFrame, "the path of a file to submit"));
	CR_TRY(ReadWireChunkEntries(reader, Chunks, kMaxChunkEntriesPerFrame, 0, "the chunks of the files to submit"));

	if (SubmitKey == UUID::Invalid())
	{
		return CR_MAKE_ERROR("A BeginSubmit request has no submit key");
	}

	if (TotalFiles == 0 || TotalFiles > kMaxSubmitFiles || TotalChunks > kMaxSubmitChunks)
	{
		return CR_MAKE_ERROR(
			"A BeginSubmit request gives {} files and {} chunks, past the {} files and {} chunks allowed",
			TotalFiles,
			TotalChunks,
			kMaxSubmitFiles,
			kMaxSubmitChunks);
	}

	return {};
}

void BeginSubmitResponse::Write(ByteWriter& writer) const
{
	writer.Write(Submitted);
	WriteWireHashes(writer, Missing);
}

Result<> BeginSubmitResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Submitted, "the submitted change"));
	CR_TRY(ReadWireHashes(reader, Missing, kMaxHashesPerFrame, "missing chunk hashes"));

	return {};
}

Result<> SendBeginSubmit(FrameStream& stream, uint64 request_id, const SubmitPlan& plan)
{
	size_t total_chunks = 0;
	CR_TRY(CheckPlanCounts(plan, total_chunks));

	BeginSubmitRequest frame;
	frame.SubmitKey = plan.SubmitKey;
	frame.Change = plan.Change;
	frame.TotalFiles = static_cast<uint32>(plan.Files.Size());
	frame.TotalChunks = static_cast<uint32>(total_chunks);
	frame.Description = plan.Description;

	const auto flush = [&stream, request_id, &frame]() -> Result<> {
		CR_TRY(SendMessage(stream, request_id, frame, EFrameFlags::More));
		frame.Description.Clear();
		frame.Files.Clear();
		frame.Chunks.Clear();

		return {};
	};

	for (const SubmitFile& file : plan.Files)
	{
		if (frame.Files.Size() == kMaxSubmitFilesPerFrame)
		{
			CR_TRY(flush());
		}

		SubmitFileRecord& record = frame.Files.EmplaceBack(file.Record);
		record.ChunkCount = static_cast<uint32>(file.Chunks.Size());
		size_t next = 0;

		while (next < file.Chunks.Size())
		{
			if (frame.Chunks.Size() == kMaxChunkEntriesPerFrame)
			{
				CR_TRY(flush());
			}

			const size_t count = std::min(file.Chunks.Size() - next, kMaxChunkEntriesPerFrame - frame.Chunks.Size());

			for (size_t index = next; index < next + count; ++index)
			{
				frame.Chunks.PushBack(file.Chunks[index]);
			}

			next += count;
		}
	}

	return SendMessage(stream, request_id, frame);
}

Result<> BeginSubmitAssembler::Add(BeginSubmitRequest&& frame, bool more)
{
	if (mbComplete)
	{
		return CR_MAKE_ERROR("A BeginSubmit request has a frame after its last");
	}

	if (!mbStarted)
	{
		if (frame.Description.IsEmpty())
		{
			return CR_MAKE_ERROR("A BeginSubmit request has no description");
		}

		mPlan.SubmitKey = frame.SubmitKey;
		mPlan.Change = frame.Change;
		mPlan.Description = std::move(frame.Description);
		mTotalFiles = frame.TotalFiles;
		mTotalChunks = frame.TotalChunks;
		mPlan.Files.Reserve(std::min<size_t>(mTotalFiles, kMaxSubmitFilesPerFrame));
		mbStarted = true;
	}
	else
	{
		if (frame.SubmitKey != mPlan.SubmitKey || frame.Change != mPlan.Change || frame.TotalFiles != mTotalFiles || frame.TotalChunks != mTotalChunks)
		{
			return CR_MAKE_ERROR("A BeginSubmit frame disagrees with the first on its key, change or totals");
		}

		if (!frame.Description.IsEmpty())
		{
			return CR_MAKE_ERROR("A BeginSubmit frame after the first has a description");
		}

		if (more && frame.Files.IsEmpty() && frame.Chunks.IsEmpty())
		{
			return CR_MAKE_ERROR("A BeginSubmit frame holds nothing and says more follow");
		}
	}

	if (frame.Files.Size() > mTotalFiles - mPlan.Files.Size())
	{
		return CR_MAKE_ERROR("A BeginSubmit request holds more files than the {} it gave", mTotalFiles);
	}

	for (SubmitFileRecord& record : frame.Files)
	{
		const bool is_removing = IsRemovingAction(record.Action);

		if (is_removing ? record.ChunkCount != 0 : record.ChunkCount == 0)
		{
			return CR_MAKE_ERROR(
				"The file {} is submitted with {} chunks for action {}",
				record.StreamPath,
				record.ChunkCount,
				record.Action);
		}

		if (is_removing && (record.Size != 0 || !record.ContentId.IsZero()))
		{
			return CR_MAKE_ERROR("The file {} is submitted for {} with content", record.StreamPath, record.Action);
		}

		if (record.ChunkCount > mTotalChunks - mDeclaredChunks)
		{
			return CR_MAKE_ERROR(
				"The file {} names {} chunks, pushing the total past the {} chunks given",
				record.StreamPath,
				record.ChunkCount,
				mTotalChunks);
		}

		mDeclaredChunks += record.ChunkCount;

		SubmitFile& file = mPlan.Files.EmplaceBack();
		file.Record = std::move(record);
	}

	CR_TRY(AddChunks(frame.Chunks));

	if (more)
	{
		return {};
	}

	mbComplete = true;

	if (mPlan.Files.Size() != mTotalFiles || mChunkCount != mTotalChunks)
	{
		return CR_MAKE_ERROR(
			"A BeginSubmit request ends with {} files and {} chunks of the {} and {} it gave",
			mPlan.Files.Size(),
			mChunkCount,
			mTotalFiles,
			mTotalChunks);
	}

	while (mFillingFile < mPlan.Files.Size())
	{
		CR_TRY(CheckFile(mPlan.Files[mFillingFile]));
		++mFillingFile;
	}

	return {};
}

Result<> BeginSubmitAssembler::AddChunks(Array<ContentChunk>& chunks)
{
	if (chunks.Size() > mTotalChunks - mChunkCount)
	{
		return CR_MAKE_ERROR("A BeginSubmit request holds more chunks than the {} it gave", mTotalChunks);
	}

	for (size_t index = 0; index < chunks.Size(); ++index)
	{
		ContentChunk& chunk = chunks[index];

		while (mFillingFile < mPlan.Files.Size() &&
		       mPlan.Files[mFillingFile].Chunks.Size() == mPlan.Files[mFillingFile].Record.ChunkCount)
		{
			CR_TRY(CheckFile(mPlan.Files[mFillingFile]));
			++mFillingFile;
		}

		if (mFillingFile == mPlan.Files.Size())
		{
			return CR_MAKE_ERROR("A BeginSubmit frame holds a chunk of a file not yet sent");
		}

		SubmitFile& filling = mPlan.Files[mFillingFile];
		Array<ContentChunk>& file_chunks = filling.Chunks;

		if (file_chunks.Size() == file_chunks.Capacity())
		{
			const size_t needed = filling.Record.ChunkCount - file_chunks.Size();
			const size_t available = chunks.Size() - index;
			file_chunks.Reserve(file_chunks.Size() + std::min(needed, available));
		}

		chunk.Offset = file_chunks.IsEmpty() ? 0 : file_chunks.Back().Offset + file_chunks.Back().Size;
		file_chunks.PushBack(chunk);
		++mChunkCount;
	}

	return {};
}

Result<> BeginSubmitAssembler::CheckFile(const SubmitFile& file) const
{
	if (file.Chunks.Size() != file.Record.ChunkCount)
	{
		return CR_MAKE_ERROR(
			"The file {} has {} of its {} chunks",
			file.Record.StreamPath,
			file.Chunks.Size(),
			file.Record.ChunkCount);
	}

	if (file.Chunks.IsEmpty())
	{
		return {};
	}

	const ContentChunk& last = file.Chunks.Back();

	if (last.Offset + last.Size != file.Record.Size)
	{
		return CR_MAKE_ERROR(
			"The chunks of {} add up to {} bytes where the file is {}",
			file.Record.StreamPath,
			last.Offset + last.Size,
			file.Record.Size);
	}

	if (file.Chunks.Size() == 1 && file.Chunks[0].Hash != file.Record.ContentId)
	{
		return CR_MAKE_ERROR("The one chunk of {} has a different hash from its content id", file.Record.StreamPath);
	}

	if (file.Chunks.Size() > 1)
	{
		for (const ContentChunk& chunk : file.Chunks)
		{
			if (chunk.Size == 0)
			{
				return CR_MAKE_ERROR("The file {} has an empty chunk among others", file.Record.StreamPath);
			}
		}
	}

	return {};
}

Result<SubmitPlan> BeginSubmitAssembler::Finish()
{
	if (!mbComplete)
	{
		return CR_MAKE_ERROR("A BeginSubmit request ended before its last frame");
	}

	return std::move(mPlan);
}

Result<SubmitPlan> ReceiveBeginSubmit(FrameStream& stream, const Frame& first_frame)
{
	const uint64 request_id = first_frame.Header.RequestId;
	BeginSubmitAssembler assembler;
	CR_TRY_ASSIGN(BeginSubmitRequest first, DecodeMessage<BeginSubmitRequest>(first_frame.Payload.ToByteView()));
	CR_TRY(assembler.Add(std::move(first), HasAnyFlag(first_frame.Header.Flags, EFrameFlags::More)));

	while (!assembler.IsComplete())
	{
		CR_TRY_ASSIGN(const Frame frame, ReadFrame(stream));

		if (frame.Header.RequestId != request_id || frame.Header.Type != EMessageType::BeginSubmit || HasAnyFlag(frame.Header.Flags, EFrameFlags::Error))
		{
			return CR_MAKE_ERROR(
				"A {} frame for request {} came in the middle of BeginSubmit request {}",
				frame.Header.Type,
				frame.Header.RequestId,
				request_id);
		}

		CR_TRY_ASSIGN(BeginSubmitRequest next, DecodeMessage<BeginSubmitRequest>(frame.Payload.ToByteView()));
		CR_TRY(assembler.Add(std::move(next), HasAnyFlag(frame.Header.Flags, EFrameFlags::More)));
	}

	return assembler.Finish();
}

Result<> SendBeginSubmitResponse(
	FrameStream& stream,
	uint64 request_id,
	ChangeId submitted,
	Span<const ContentHash> missing)
{
	BeginSubmitResponse frame;
	frame.Submitted = submitted;
	size_t next = 0;

	do
	{
		const size_t count = std::min(missing.Size() - next, kMaxHashesPerFrame);
		frame.Missing.Clear();
		frame.Missing.Reserve(count);

		for (size_t index = next; index < next + count; ++index)
		{
			frame.Missing.PushBack(missing[index]);
		}

		next += count;
		CR_TRY(SendMessage(stream, request_id, frame, next < missing.Size() ? EFrameFlags::More : EFrameFlags::None));
	} while (next < missing.Size());

	return {};
}

Result<BeginSubmitResult, RemoteError> ReceiveBeginSubmitResponse(FrameStream& stream, uint64 request_id)
{
	BeginSubmitResult result;
	bool is_first = true;
	CR_TRY(ReceiveMessageStream<BeginSubmitResponse>(stream, request_id, [&result, &is_first](BeginSubmitResponse&& frame) -> Result<> {
		if (!is_first && frame.Submitted != result.Submitted)
		{
			return CR_MAKE_ERROR("The frames of a BeginSubmit answer disagree on the submitted change");
		}

		if (result.Missing.Size() + frame.Missing.Size() > kMaxSubmitChunks)
		{
			return CR_MAKE_ERROR("A BeginSubmit answer names more missing chunks than a submit can hold");
		}

		is_first = false;
		result.Submitted = frame.Submitted;

		for (const ContentHash& hash : frame.Missing)
		{
			result.Missing.PushBack(hash);
		}

		return {};
	}));

	return result;
}

void CommitSubmitRequest::Write(ByteWriter& writer) const
{
	WriteWire(writer, SubmitKey);
	writer.Write(Change);
}

Result<> CommitSubmitRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, SubmitKey, "the submit key"));
	CR_TRY(ReadWire(reader, Change, "the pending change"));

	if (SubmitKey == UUID::Invalid())
	{
		return CR_MAKE_ERROR("A CommitSubmit request has no submit key");
	}

	return {};
}

void CommitSubmitResponse::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	writer.Write(Time);
	writer.Write(bAlreadyCommitted);
}

Result<> CommitSubmitResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the change"));
	CR_TRY(ReadWire(reader, Time, "the time"));
	CR_TRY(ReadWireBool(reader, bAlreadyCommitted, "whether it was already committed"));

	return {};
}

void SubmitShelfRequest::Write(ByteWriter& writer) const
{
	WriteWire(writer, SubmitKey);
	writer.Write(Change);
	writer.WriteString(Description.View());
}

Result<> SubmitShelfRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, SubmitKey, "the submit key"));
	CR_TRY(ReadWire(reader, Change, "the shelf pending change"));
	CR_TRY(ReadWireString(reader, Description, kMaxWireTextSize, "the description"));

	if (SubmitKey == UUID::Invalid())
	{
		return CR_MAKE_ERROR("A SubmitShelf request has no submit key");
	}

	if (Change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("A SubmitShelf request must name a numbered pending change");
	}

	return {};
}

void SubmitShelfResponse::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	writer.Write(Time);
	writer.Write(bAlreadyCommitted);
}

Result<> SubmitShelfResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the change"));
	CR_TRY(ReadWire(reader, Time, "the time"));
	CR_TRY(ReadWireBool(reader, bAlreadyCommitted, "whether it was already committed"));

	return {};
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/ShelfMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/ContentMessages.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

#include <algorithm>
#include <utility>

namespace CR {

namespace {

constexpr size_t kShelveHeadWireSize = 8 + 4 + 4 + 4 + 4;

static_assert(
	kShelveHeadWireSize + kMaxSubmitFilesPerFrame * SubmitFileRecord::kMaxWireSize + kMaxChunkEntriesPerFrame * kChunkEntryWireSize <=
		kMaxFramePayload,
	"A ShelveFiles frame with the most files and chunks at their largest must fit");

Result<> CheckShelvePlanCounts(const ShelvePlan& plan, size_t& out_chunks)
{
	out_chunks = 0;

	if (plan.Change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("A shelf must belong to a numbered pending change");
	}

	if (plan.Files.IsEmpty() || plan.Files.Size() > kMaxSubmitFiles)
	{
		return CR_MAKE_ERROR("A shelf request holds {} files, which isn't 1 to {}", plan.Files.Size(), kMaxSubmitFiles);
	}

	for (const SubmitFile& file : plan.Files)
	{
		out_chunks += file.Chunks.Size();
	}

	if (out_chunks > kMaxSubmitChunks)
	{
		return CR_MAKE_ERROR("A shelf request holds {} chunks, more than the {} allowed", out_chunks, kMaxSubmitChunks);
	}

	return {};
}

} // namespace

void ShelveFilesRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	writer.Write(TotalFiles);
	writer.Write(TotalChunks);
	WriteWireRecords(writer, Files);
	WriteWireChunkEntries(writer, Chunks);
}

Result<> ShelveFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWire(reader, TotalFiles, "the total file count"));
	CR_TRY(ReadWire(reader, TotalChunks, "the total chunk count"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxSubmitFilesPerFrame, "the path of a file to shelve"));
	CR_TRY(ReadWireChunkEntries(reader, Chunks, kMaxChunkEntriesPerFrame, 0, "the chunks of the files to shelve"));

	if (Change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("A ShelveFiles request must name a numbered pending change");
	}

	if (TotalFiles == 0 || TotalFiles > kMaxSubmitFiles || TotalChunks > kMaxSubmitChunks)
	{
		return CR_MAKE_ERROR(
			"A ShelveFiles request gives {} files and {} chunks, past the {} files and {} chunks allowed",
			TotalFiles,
			TotalChunks,
			kMaxSubmitFiles,
			kMaxSubmitChunks);
	}

	return {};
}

void ShelveFilesResponse::Write(ByteWriter& writer) const
{
	writer.Write(bStored);
	writer.Write(Change);
	writer.Write(Time);
	writer.Write(FileCount);
	writer.Write(TotalBytes);
	WriteWireHashes(writer, Missing);
}

Result<> ShelveFilesResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireBool(reader, bStored, "whether the shelf was stored"));
	CR_TRY(ReadWire(reader, Change, "the shelved pending change"));
	CR_TRY(ReadWire(reader, Time, "the shelf time"));
	CR_TRY(ReadWire(reader, FileCount, "the shelf file count"));
	CR_TRY(ReadWire(reader, TotalBytes, "the shelf total bytes"));
	CR_TRY(ReadWireHashes(reader, Missing, kMaxHashesPerFrame, "missing chunk hashes"));

	return {};
}

Result<> SendShelveFiles(FrameStream& stream, uint64 request_id, const ShelvePlan& plan)
{
	size_t total_chunks = 0;
	CR_TRY(CheckShelvePlanCounts(plan, total_chunks));

	ShelveFilesRequest frame;
	frame.Change = plan.Change;
	frame.TotalFiles = static_cast<uint32>(plan.Files.Size());
	frame.TotalChunks = static_cast<uint32>(total_chunks);

	const auto flush = [&stream, request_id, &frame]() -> Result<> {
		CR_TRY(SendMessage(stream, request_id, frame, EFrameFlags::More));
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

Result<> ShelveFilesAssembler::Add(ShelveFilesRequest&& frame, bool more)
{
	if (mbComplete)
	{
		return CR_MAKE_ERROR("A ShelveFiles request has a frame after its last");
	}

	if (!mbStarted)
	{
		mPlan.Change = frame.Change;
		mTotalFiles = frame.TotalFiles;
		mTotalChunks = frame.TotalChunks;
		mPlan.Files.Reserve(std::min<size_t>(mTotalFiles, kMaxSubmitFilesPerFrame));
		mbStarted = true;
	}
	else
	{
		if (frame.Change != mPlan.Change || frame.TotalFiles != mTotalFiles || frame.TotalChunks != mTotalChunks)
		{
			return CR_MAKE_ERROR("A ShelveFiles frame disagrees with the first on its change or totals");
		}

		if (more && frame.Files.IsEmpty() && frame.Chunks.IsEmpty())
		{
			return CR_MAKE_ERROR("A ShelveFiles frame holds nothing and says more follow");
		}
	}

	if (frame.Files.Size() > mTotalFiles - mPlan.Files.Size())
	{
		return CR_MAKE_ERROR("A ShelveFiles request holds more files than the {} it gave", mTotalFiles);
	}

	for (SubmitFileRecord& record : frame.Files)
	{
		const bool is_removing = IsRemovingAction(record.Action);

		if (is_removing ? record.ChunkCount != 0 : record.ChunkCount == 0)
		{
			return CR_MAKE_ERROR(
				"The file {} is shelved with {} chunks for action {}",
				record.StreamPath,
				record.ChunkCount,
				record.Action);
		}

		if (is_removing && (record.Size != 0 || !record.ContentId.IsZero()))
		{
			return CR_MAKE_ERROR("The file {} is shelved for {} with content", record.StreamPath, record.Action);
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
			"A ShelveFiles request ends with {} files and {} chunks of the {} and {} it gave",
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

Result<> ShelveFilesAssembler::AddChunks(Array<ContentChunk>& chunks)
{
	if (chunks.Size() > mTotalChunks - mChunkCount)
	{
		return CR_MAKE_ERROR("A ShelveFiles request holds more chunks than the {} it gave", mTotalChunks);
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
			return CR_MAKE_ERROR("A ShelveFiles frame holds a chunk of a file not yet sent");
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

Result<> ShelveFilesAssembler::CheckFile(const SubmitFile& file) const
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

Result<ShelvePlan> ShelveFilesAssembler::Finish()
{
	if (!mbComplete)
	{
		return CR_MAKE_ERROR("A ShelveFiles request ended before its last frame");
	}

	return std::move(mPlan);
}

Result<ShelvePlan> ReceiveShelveFiles(FrameStream& stream, const Frame& first_frame)
{
	const uint64 request_id = first_frame.Header.RequestId;
	ShelveFilesAssembler assembler;
	CR_TRY_ASSIGN(ShelveFilesRequest first, DecodeMessage<ShelveFilesRequest>(first_frame.Payload.ToByteView()));
	CR_TRY(assembler.Add(std::move(first), HasAnyFlag(first_frame.Header.Flags, EFrameFlags::More)));

	while (!assembler.IsComplete())
	{
		CR_TRY_ASSIGN(const Frame frame, ReadFrame(stream));

		if (frame.Header.RequestId != request_id || frame.Header.Type != EMessageType::ShelveFiles || HasAnyFlag(frame.Header.Flags, EFrameFlags::Error))
		{
			return CR_MAKE_ERROR(
				"A {} frame for request {} came in the middle of ShelveFiles request {}",
				frame.Header.Type,
				frame.Header.RequestId,
				request_id);
		}

		CR_TRY_ASSIGN(ShelveFilesRequest next, DecodeMessage<ShelveFilesRequest>(frame.Payload.ToByteView()));
		CR_TRY(assembler.Add(std::move(next), HasAnyFlag(frame.Header.Flags, EFrameFlags::More)));
	}

	return assembler.Finish();
}

Result<> SendShelveFilesResponse(
	FrameStream& stream,
	uint64 request_id,
	bool stored,
	PendingChangeId change,
	uint64 time,
	uint32 file_count,
	uint64 total_bytes,
	Span<const ContentHash> missing)
{
	ShelveFilesResponse frame;
	frame.bStored = stored;
	frame.Change = change;
	frame.Time = time;
	frame.FileCount = file_count;
	frame.TotalBytes = total_bytes;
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

Result<ShelveFilesResult, RemoteError> ReceiveShelveFilesResponse(FrameStream& stream, uint64 request_id)
{
	ShelveFilesResult result;
	bool is_first = true;
	CR_TRY(ReceiveMessageStream<ShelveFilesResponse>(stream, request_id, [&result, &is_first](ShelveFilesResponse&& frame) -> Result<> {
		if (!is_first && (frame.bStored != result.bStored || frame.Change != result.Change))
		{
			return CR_MAKE_ERROR("The frames of a ShelveFiles answer disagree on the stored shelf");
		}

		if (result.Missing.Size() + frame.Missing.Size() > kMaxSubmitChunks)
		{
			return CR_MAKE_ERROR("A ShelveFiles answer names more missing chunks than a shelf can hold");
		}

		is_first = false;
		result.bStored = frame.bStored;
		result.Change = frame.Change;
		result.Time = frame.Time;
		result.FileCount = frame.FileCount;
		result.TotalBytes = frame.TotalBytes;

		for (const ContentHash& hash : frame.Missing)
		{
			result.Missing.PushBack(hash);
		}

		return {};
	}));

	return result;
}

void ListShelvesRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(UserName.View());
	writer.WriteString(Stream.View());
	writer.Write(DescriptionLimit);
}

Result<> ListShelvesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireString(reader, UserName, kMaxWireNameSize, "the user name filter"));
	CR_TRY(ReadWireOptionalStreamRoot(reader, Stream, "the stream filter"));
	CR_TRY(ReadWire(reader, DescriptionLimit, "the description limit"));

	return {};
}

void ListShelvesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Shelves);
}

Result<> ListShelvesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Shelves, kMaxShelfRecordsPerFrame, "a shelf");
}

void DescribeShelfRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	WriteWireStrings(writer, Patterns);
}

Result<> DescribeShelfRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the shelf pending change"));
	CR_TRY(ReadWireStrings(reader, Patterns, kMaxPatternsPerRequest, ReadWireStreamPattern, "the shelf patterns"));

	if (Change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("DescribeShelf must name a numbered pending change");
	}

	return {};
}

void DescribeShelfResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Shelf);
	WriteWireRecords(writer, Files);
}

Result<> DescribeShelfResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Shelf, "the shelf"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxShelvedFileRecordsPerFrame, "a shelved file"));

	return {};
}

void DeleteShelfRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	WriteWireStrings(writer, Patterns);
}

Result<> DeleteShelfRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the shelf pending change"));
	CR_TRY(ReadWireStrings(reader, Patterns, kMaxPatternsPerRequest, ReadWireStreamPattern, "the delete shelf patterns"));

	if (Change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("DeleteShelf must name a numbered pending change");
	}

	return {};
}

void DeleteShelfResponse::Write(ByteWriter& writer) const
{
	writer.Write(bDeleted);
	writer.Write(FilesRemoved);
	writer.Write(FilesRemaining);
}

Result<> DeleteShelfResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireBool(reader, bDeleted, "whether the shelf was deleted"));
	CR_TRY(ReadWire(reader, FilesRemoved, "the number of shelved files removed"));
	CR_TRY(ReadWire(reader, FilesRemaining, "the number of shelved files remaining"));

	return {};
}

void WriteWire(ByteWriter& writer, const UnshelveFileEntry& entry)
{
	writer.WriteString(entry.StreamPath.View());
	writer.Write(entry.HaveChange);
}

Result<> ReadWire(MemoryByteReader& reader, UnshelveFileEntry& out_entry, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_entry.StreamPath, field));
	CR_TRY(ReadWire(reader, out_entry.HaveChange, "a file's have change"));

	return {};
}

void UnshelveFilesRequest::Write(ByteWriter& writer) const
{
	writer.Write(ShelfChange);
	writer.Write(TargetChange);
	writer.Write(bForce);
	WriteWireRecords(writer, Files);
}

Result<> UnshelveFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, ShelfChange, "the shelf pending change"));
	CR_TRY(ReadWire(reader, TargetChange, "the target pending change"));
	CR_TRY(ReadWireBool(reader, bForce, "whether to force unshelve"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxUnshelveFilesPerRequest, "a file to unshelve"));

	if (ShelfChange == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("UnshelveFiles must name a numbered pending change for the shelf");
	}

	if (Files.IsEmpty())
	{
		return CR_MAKE_ERROR("UnshelveFiles needs at least one file");
	}

	return {};
}

void WriteWire(ByteWriter& writer, const UnshelveFileResult& record)
{
	WriteWire(writer, record.Opened);
	writer.Write(record.Outcome);
	writer.Write(record.TargetBase);
	WriteWire(writer, record.ContentId);
	writer.Write(record.Size);
	writer.Write(static_cast<uint32>(record.ChangesBetween.Size()));

	for (const ChangeId change : record.ChangesBetween)
	{
		writer.Write(change);
	}

	writer.WriteString(record.RefusalDetail.View());
}

Result<> ReadWire(MemoryByteReader& reader, UnshelveFileResult& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Opened, field));
	CR_TRY(ReadWireEnum(reader, out_record.Outcome, "an unshelve outcome"));
	CR_TRY(ReadWire(reader, out_record.TargetBase, "an unshelve target base"));
	CR_TRY(ReadWire(reader, out_record.ContentId, "a shelved file's content id"));
	CR_TRY(ReadWire(reader, out_record.Size, "a shelved file's size"));
	CR_TRY_ASSIGN(
		const uint32 change_count,
		ReadWireCount(reader, kMaxUnshelveChangesBetween, sizeof(ChangeId), "intermediate changes"));
	out_record.ChangesBetween.Clear();
	out_record.ChangesBetween.Reserve(change_count);

	for (uint32 index = 0; index < change_count; ++index)
	{
		ChangeId change = {};
		CR_TRY(ReadWire(reader, change, "an intermediate change"));
		out_record.ChangesBetween.PushBack(change);
	}

	CR_TRY(ReadWireString(reader, out_record.RefusalDetail, kMaxUnshelveRefusalDetailSize, "an unshelve refusal detail"));

	return {};
}

void UnshelveFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> UnshelveFilesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxUnshelveFilesPerRequest, "an unshelved file");
}

} // namespace CR

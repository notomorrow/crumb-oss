// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/RemoteError.hpp>
#include <Crumb/Common/Protocol/SubmitMessages.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class FrameStream;

CR_DECLARE_ENUM_TYPED(
	EUnshelveOutcome,
	uint8,
	Opened = 0,
	OpenedNeedsResolve = 1,
	ScheduleShelfResolve = 2,
	ReplaceLocal = 3,
	Refused = 4);

struct ShelvePlan
{
	PendingChangeId Change = kDefaultPendingChange;
	Array<SubmitFile> Files;

	bool operator==(const ShelvePlan& other) const = default;
};

struct ShelveFilesRequest
{
	static constexpr EMessageType kType = EMessageType::ShelveFiles;

	PendingChangeId Change = kDefaultPendingChange;
	uint32 TotalFiles = 0;
	uint32 TotalChunks = 0;
	Array<SubmitFileRecord> Files;
	Array<ContentChunk> Chunks;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ShelveFilesResponse
{
	static constexpr EMessageType kType = EMessageType::ShelveFiles;

	bool bStored = false;
	PendingChangeId Change = kDefaultPendingChange;
	uint64 Time = 0;
	uint32 FileCount = 0;
	uint64 TotalBytes = 0;
	Array<ContentHash> Missing;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

Result<> SendShelveFiles(FrameStream& stream, uint64 request_id, const ShelvePlan& plan);

class ShelveFilesAssembler
{
public:
	Result<> Add(ShelveFilesRequest&& frame, bool more);

	CR_FORCEINLINE bool IsComplete() const
	{
		return mbComplete;
	}

	Result<ShelvePlan> Finish();

private:
	Result<> AddChunks(Array<ContentChunk>& chunks);
	Result<> CheckFile(const SubmitFile& file) const;

	ShelvePlan mPlan;
	uint32 mTotalFiles = 0;
	uint32 mTotalChunks = 0;
	size_t mDeclaredChunks = 0;
	size_t mChunkCount = 0;
	size_t mFillingFile = 0;
	bool mbStarted = false;
	bool mbComplete = false;
};

Result<ShelvePlan> ReceiveShelveFiles(FrameStream& stream, const Frame& first_frame);

Result<> SendShelveFilesResponse(
	FrameStream& stream,
	uint64 request_id,
	bool stored,
	PendingChangeId change,
	uint64 time,
	uint32 file_count,
	uint64 total_bytes,
	Span<const ContentHash> missing);

struct ShelveFilesResult
{
	bool bStored = false;
	PendingChangeId Change = kDefaultPendingChange;
	uint64 Time = 0;
	uint32 FileCount = 0;
	uint64 TotalBytes = 0;
	Array<ContentHash> Missing;
};

Result<ShelveFilesResult, RemoteError> ReceiveShelveFilesResponse(FrameStream& stream, uint64 request_id);

struct ListShelvesRequest
{
	static constexpr EMessageType kType = EMessageType::ListShelves;

	String UserName;
	String Stream;
	uint32 DescriptionLimit = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListShelvesResponse
{
	static constexpr EMessageType kType = EMessageType::ListShelves;

	Array<ShelfRecord> Shelves;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DescribeShelfRequest
{
	static constexpr EMessageType kType = EMessageType::DescribeShelf;

	PendingChangeId Change = kDefaultPendingChange;
	Array<String> Patterns;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DescribeShelfResponse
{
	static constexpr EMessageType kType = EMessageType::DescribeShelf;

	ShelfRecord Shelf;
	Array<ShelvedFileRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DeleteShelfRequest
{
	static constexpr EMessageType kType = EMessageType::DeleteShelf;

	PendingChangeId Change = kDefaultPendingChange;
	Array<String> Patterns;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DeleteShelfResponse
{
	static constexpr EMessageType kType = EMessageType::DeleteShelf;

	bool bDeleted = false;
	uint32 FilesRemoved = 0;
	uint32 FilesRemaining = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UnshelveFileEntry
{
	static constexpr size_t kMinWireSize = 4 + 8;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize;

	String StreamPath;
	ChangeId HaveChange = {};

	bool operator==(const UnshelveFileEntry& other) const = default;
};

void WriteWire(ByteWriter& writer, const UnshelveFileEntry& entry);
Result<> ReadWire(MemoryByteReader& reader, UnshelveFileEntry& out_entry, StringView field);

struct UnshelveFilesRequest
{
	static constexpr EMessageType kType = EMessageType::UnshelveFiles;

	PendingChangeId ShelfChange = kDefaultPendingChange;
	PendingChangeId TargetChange = kDefaultPendingChange;
	bool bForce = false;
	Array<UnshelveFileEntry> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UnshelveFileResult
{
	static constexpr size_t kMinWireSize = OpenedRecord::kMinWireSize + 1 + 8 + ContentHash::kSize + 8 + 4 + 4;
	static constexpr size_t kMaxWireSize =
		OpenedRecord::kMaxWireSize + 1 + 8 + ContentHash::kSize + 8 + 4 + kMaxUnshelveChangesBetween * 8 + 4 + kMaxUnshelveRefusalDetailSize;

	OpenedRecord Opened;
	EUnshelveOutcome Outcome = EUnshelveOutcome::Opened;
	ChangeId TargetBase = {};
	ContentHash ContentId;
	uint64 Size = 0;
	Array<ChangeId> ChangesBetween;
	String RefusalDetail;

	bool operator==(const UnshelveFileResult& other) const = default;
};

void WriteWire(ByteWriter& writer, const UnshelveFileResult& record);
Result<> ReadWire(MemoryByteReader& reader, UnshelveFileResult& out_record, StringView field);

struct UnshelveFilesResponse
{
	static constexpr EMessageType kType = EMessageType::UnshelveFiles;

	Array<UnshelveFileResult> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

static_assert(
	kMaxUnshelveFilesPerRequest * UnshelveFileResult::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of UnshelveFileResults at their largest must fit");

} // namespace CR

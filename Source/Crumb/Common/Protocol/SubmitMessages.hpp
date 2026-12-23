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
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/RemoteError.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

class FrameStream;

inline constexpr size_t kMaxSubmitFilesPerFrame = 256;

struct SubmitFileRecord
{
	static constexpr size_t kMinWireSize = 4 + 1 + 8 + kFileTypeWireSize + ContentHash::kSize + 8 + 4 + 4;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize + kMaxDepotPathSize;

	String StreamPath;
	EFileAction Action = EFileAction::Add;
	ChangeId BaseChange = {};
	FileType Type;
	ContentHash ContentId;
	uint64 Size = 0;
	uint32 ChunkCount = 0;
	String MoveSource;

	bool operator==(const SubmitFileRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const SubmitFileRecord& record);
Result<> ReadWire(MemoryByteReader& reader, SubmitFileRecord& out_record, StringView field);

struct SubmitFile
{
	SubmitFileRecord Record;
	Array<ContentChunk> Chunks;

	bool operator==(const SubmitFile& other) const = default;
};

struct SubmitPlan
{
	UUID SubmitKey = UUID::Invalid();
	PendingChangeId Change = kDefaultPendingChange;
	String Description;
	Array<SubmitFile> Files;

	bool operator==(const SubmitPlan& other) const = default;
};

struct BeginSubmitRequest
{
	static constexpr EMessageType kType = EMessageType::BeginSubmit;

	UUID SubmitKey = UUID::Invalid();
	PendingChangeId Change = kDefaultPendingChange;
	uint32 TotalFiles = 0;
	uint32 TotalChunks = 0;
	String Description;
	Array<SubmitFileRecord> Files;
	Array<ContentChunk> Chunks;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct BeginSubmitResponse
{
	static constexpr EMessageType kType = EMessageType::BeginSubmit;

	ChangeId Submitted = {};
	Array<ContentHash> Missing;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

Result<> SendBeginSubmit(FrameStream& stream, uint64 request_id, const SubmitPlan& plan);

class BeginSubmitAssembler
{
public:
	Result<> Add(BeginSubmitRequest&& frame, bool more);

	CR_FORCEINLINE bool IsComplete() const
	{
		return mbComplete;
	}

	Result<SubmitPlan> Finish();

private:
	Result<> AddChunks(Array<ContentChunk>& chunks);
	Result<> CheckFile(const SubmitFile& file) const;

	SubmitPlan mPlan;
	uint32 mTotalFiles = 0;
	uint32 mTotalChunks = 0;
	size_t mDeclaredChunks = 0;
	size_t mChunkCount = 0;
	size_t mFillingFile = 0;
	bool mbStarted = false;
	bool mbComplete = false;
};

Result<SubmitPlan> ReceiveBeginSubmit(FrameStream& stream, const Frame& first_frame);

Result<> SendBeginSubmitResponse(
	FrameStream& stream,
	uint64 request_id,
	ChangeId submitted,
	Span<const ContentHash> missing);

struct BeginSubmitResult
{
	ChangeId Submitted = {};
	Array<ContentHash> Missing;
};

Result<BeginSubmitResult, RemoteError> ReceiveBeginSubmitResponse(FrameStream& stream, uint64 request_id);

struct CommitSubmitRequest
{
	static constexpr EMessageType kType = EMessageType::CommitSubmit;

	UUID SubmitKey = UUID::Invalid();
	PendingChangeId Change = kDefaultPendingChange;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CommitSubmitResponse
{
	static constexpr EMessageType kType = EMessageType::CommitSubmit;

	ChangeId Change = {};
	uint64 Time = 0;
	bool bAlreadyCommitted = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct SubmitShelfRequest
{
	static constexpr EMessageType kType = EMessageType::SubmitShelf;

	UUID SubmitKey = UUID::Invalid();
	PendingChangeId Change = kDefaultPendingChange;
	String Description;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct SubmitShelfResponse
{
	static constexpr EMessageType kType = EMessageType::SubmitShelf;

	ChangeId Change = {};
	uint64 Time = 0;
	bool bAlreadyCommitted = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

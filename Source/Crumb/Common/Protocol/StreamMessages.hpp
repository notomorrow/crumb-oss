// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct StreamRecord
{
	static constexpr size_t kMinWireSize = 8 + 4 + 4 + 4 + 4 + 8 + 1;
	static constexpr size_t kMaxWireSize =
		kMinWireSize + kMaxStreamRootSize + kMaxWireNameSize + kMaxWireNameSize + kMaxStreamRootSize;

	StreamId Stream = {};
	String Root;
	String DepotName;
	String Name;
	String ParentRoot;
	ChangeId CreatedChange = {};
	bool bClosed = false;

	bool operator==(const StreamRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const StreamRecord& record);
Result<> ReadWire(MemoryByteReader& reader, StreamRecord& out_record, StringView field);

struct CreateStreamRequest
{
	static constexpr EMessageType kType = EMessageType::CreateStream;

	String Root;
	String ParentRoot;
	ChangeId AtChange = kHeadChange;
	String Description;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreateStreamResponse
{
	static constexpr EMessageType kType = EMessageType::CreateStream;

	StreamRecord Stream;
	ChangeId Change = {};
	uint64 FileCount = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListStreamsRequest
{
	static constexpr EMessageType kType = EMessageType::ListStreams;

	String DepotName;
	bool bIncludeClosed = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListStreamsResponse
{
	static constexpr EMessageType kType = EMessageType::ListStreams;

	Array<StreamRecord> Streams;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CloseStreamRequest
{
	static constexpr EMessageType kType = EMessageType::CloseStream;

	String Root;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CloseStreamResponse
{
	static constexpr EMessageType kType = EMessageType::CloseStream;

	StreamRecord Stream;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

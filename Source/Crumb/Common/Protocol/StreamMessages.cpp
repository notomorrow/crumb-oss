// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/StreamMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

void WriteWire(ByteWriter& writer, const StreamRecord& record)
{
	writer.Write(record.Stream);
	writer.WriteString(record.Root.View());
	writer.WriteString(record.DepotName.View());
	writer.WriteString(record.Name.View());
	writer.WriteString(record.ParentRoot.View());
	writer.Write(record.CreatedChange);
	writer.Write(record.bClosed);
}

Result<> ReadWire(MemoryByteReader& reader, StreamRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Stream, field));
	CR_TRY(ReadWireStreamRoot(reader, out_record.Root, "a stream's root"));
	CR_TRY(ReadWireString(reader, out_record.DepotName, kMaxWireNameSize, "a stream's depot"));
	CR_TRY(ReadWireString(reader, out_record.Name, kMaxWireNameSize, "a stream's name"));
	CR_TRY(ReadWireOptionalStreamRoot(reader, out_record.ParentRoot, "a stream's parent"));
	CR_TRY(ReadWire(reader, out_record.CreatedChange, "a stream's created change"));
	CR_TRY(ReadWireBool(reader, out_record.bClosed, "whether a stream is closed"));

	return {};
}

void CreateStreamRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Root.View());
	writer.WriteString(ParentRoot.View());
	writer.Write(AtChange);
	writer.WriteString(Description.View());
}

Result<> CreateStreamRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStreamRoot(reader, Root, "the new stream"));
	CR_TRY(ReadWireStreamRoot(reader, ParentRoot, "the parent stream"));
	CR_TRY(ReadWire(reader, AtChange, "the change to branch from"));
	CR_TRY(ReadWireString(reader, Description, kMaxWireTextSize, "the description"));

	return {};
}

void CreateStreamResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Stream);
	writer.Write(Change);
	writer.Write(FileCount);
}

Result<> CreateStreamResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Stream, "the created stream"));
	CR_TRY(ReadWire(reader, Change, "the branch change"));
	CR_TRY(ReadWire(reader, FileCount, "the branched file count"));

	return {};
}

void ListStreamsRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(DepotName.View());
	writer.Write(bIncludeClosed);
}

Result<> ListStreamsRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireString(reader, DepotName, kMaxWireNameSize, "the depot"));
	CR_TRY(ReadWireBool(reader, bIncludeClosed, "whether to include closed streams"));

	return {};
}

void ListStreamsResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Streams);
}

Result<> ListStreamsResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Streams, kMaxFileRecordsPerFrame, "streams");
}

void CloseStreamRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Root.View());
}

Result<> CloseStreamRequest::Read(MemoryByteReader& reader)
{
	return ReadWireStreamRoot(reader, Root, "the stream");
}

void CloseStreamResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Stream);
}

Result<> CloseStreamResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Stream, "the closed stream");
}

} // namespace CR

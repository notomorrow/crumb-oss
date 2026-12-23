// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/ResolveMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

static_assert(
	kMaxOpenedRecordsPerFrame * ResolveFileEntry::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A RecordResolve request with the most files at their largest must fit one frame");

} // namespace

void WriteWire(ByteWriter& writer, const ScheduleResolveEntry& entry)
{
	writer.WriteString(entry.StreamPath.View());
	writer.Write(entry.HaveChange);
}

Result<> ReadWire(MemoryByteReader& reader, ScheduleResolveEntry& out_entry, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_entry.StreamPath, field));
	CR_TRY(ReadWire(reader, out_entry.HaveChange, "a file's have change"));

	if (out_entry.HaveChange == kHeadChange)
	{
		return CR_MAKE_ERROR("A message gives head as the change {} is at, where a number is needed", out_entry.StreamPath);
	}

	return {};
}

void ScheduleResolveRequest::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> ScheduleResolveRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "synced files"));

	if (Files.IsEmpty())
	{
		return CR_MAKE_ERROR("A ScheduleResolve request names no files");
	}

	return {};
}

void ScheduleResolveResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> ScheduleResolveResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "opened files");
}

void WriteWire(ByteWriter& writer, const ResolveFileEntry& entry)
{
	writer.WriteString(entry.StreamPath.View());
	writer.Write(entry.NewBase);
	writer.Write(entry.How);
}

Result<> ReadWire(MemoryByteReader& reader, ResolveFileEntry& out_entry, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_entry.StreamPath, field));
	CR_TRY(ReadWire(reader, out_entry.NewBase, "a file's new base"));
	CR_TRY(ReadWireEnum(reader, out_entry.How, "how a file was resolved"));

	if (out_entry.How == EResolveType::None)
	{
		return CR_MAKE_ERROR("A message resolves {} without saying how", out_entry.StreamPath);
	}

	if (out_entry.NewBase == ChangeId(0) || out_entry.NewBase == kHeadChange)
	{
		return CR_MAKE_ERROR("A message resolves {} without naming the change of its new base", out_entry.StreamPath);
	}

	return {};
}

void RecordResolveRequest::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> RecordResolveRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "resolved files"));

	if (Files.IsEmpty())
	{
		return CR_MAKE_ERROR("A RecordResolve request names no files");
	}

	return {};
}

void RecordResolveResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> RecordResolveResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "opened files");
}

} // namespace CR

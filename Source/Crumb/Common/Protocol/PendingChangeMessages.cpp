// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/PendingChangeMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

Result<> CheckNumberedChange(PendingChangeId change, StringView message_name)
{
	if (change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("A {} request names the default pending change, which it can't change", message_name);
	}

	return {};
}

} // namespace

void CreatePendingChangeRequest::Write(ByteWriter& writer) const
{
	WriteWire(writer, CreateKey);
	writer.WriteString(Description.View());
}

Result<> CreatePendingChangeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, CreateKey, "the create key"));
	CR_TRY(ReadWireString(reader, Description, kMaxWireTextSize, "the description"));

	if (CreateKey == UUID::Invalid())
	{
		return CR_MAKE_ERROR("A CreatePendingChange request has no create key");
	}

	return {};
}

void CreatePendingChangeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Change);
	writer.Write(bCreated);
}

Result<> CreatePendingChangeResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWireBool(reader, bCreated, "whether the change was created"));

	return {};
}

void UpdatePendingChangeRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	writer.WriteString(Description.View());
}

Result<> UpdatePendingChangeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWireString(reader, Description, kMaxWireTextSize, "the description"));

	return CheckNumberedChange(Change, "UpdatePendingChange");
}

void UpdatePendingChangeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Change);
}

Result<> UpdatePendingChangeResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Change, "the pending change");
}

void DeletePendingChangeRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
}

Result<> DeletePendingChangeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the pending change"));

	return CheckNumberedChange(Change, "DeletePendingChange");
}

void DeletePendingChangeResponse::Write(ByteWriter& writer) const
{
	writer.Write(bDeleted);
}

Result<> DeletePendingChangeResponse::Read(MemoryByteReader& reader)
{
	return ReadWireBool(reader, bDeleted, "whether the change was deleted");
}

void ListPendingChangesRequest::Write(ByteWriter& writer) const
{
	writer.Write(bAllWorkspaces);
}

Result<> ListPendingChangesRequest::Read(MemoryByteReader& reader)
{
	return ReadWireBool(reader, bAllWorkspaces, "whether every workspace is listed");
}

void ListPendingChangesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Changes);
}

Result<> ListPendingChangesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Changes, kMaxPendingChangeRecordsPerFrame, "pending changes");
}

} // namespace CR

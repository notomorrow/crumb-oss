// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/PancakeMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

Result<> ReadWireStackName(MemoryByteReader& reader, String& out_name)
{
	CR_TRY(ReadWireString(reader, out_name, kMaxPancakeNameSize, "a stack's name"));

	if (Result<> valid = ValidateStackName(out_name.View()); !valid)
	{
		return CR_MAKE_ERROR("A message gives a refused stack name: {}", valid.error().Message());
	}

	return {};
}

Result<> ReadWireOptionalVersion(MemoryByteReader& reader, String& out_version)
{
	CR_TRY(ReadWireString(reader, out_version, kMaxPancakeNameSize, "a pancake's version"));

	if (out_version.IsEmpty())
	{
		return {};
	}

	if (Result<> valid = ValidatePancakeVersion(out_version.View()); !valid)
	{
		return CR_MAKE_ERROR("A message gives a refused version: {}", valid.error().Message());
	}

	return {};
}

Result<> ReadWireVersion(MemoryByteReader& reader, String& out_version)
{
	CR_TRY(ReadWireOptionalVersion(reader, out_version));

	if (out_version.IsEmpty())
	{
		return CR_MAKE_ERROR("A message gives an empty version for a pancake");
	}

	return {};
}

} // namespace

void WriteWire(ByteWriter& writer, const StackRecord& record)
{
	writer.WriteString(record.Name.View());
	writer.WriteString(record.Stream.View());
	writer.Write(record.CreateTime);
	writer.WriteString(record.TopVersion.View());
	writer.Write(record.TopChange);
}

Result<> ReadWire(MemoryByteReader& reader, StackRecord& out_record, StringView)
{
	CR_TRY(ReadWireStackName(reader, out_record.Name));
	CR_TRY(ReadWireStreamRoot(reader, out_record.Stream, "a stack's stream"));
	CR_TRY(ReadWire(reader, out_record.CreateTime, "a stack's create time"));
	CR_TRY(ReadWireOptionalVersion(reader, out_record.TopVersion));
	CR_TRY(ReadWire(reader, out_record.TopChange, "a stack's top change"));

	return {};
}

void WriteWire(ByteWriter& writer, const PancakeRecord& record)
{
	writer.WriteString(record.Stack.View());
	writer.WriteString(record.Stream.View());
	writer.Write(record.Number);
	writer.WriteString(record.Version.View());
	writer.Write(record.Change);
	writer.WriteString(record.UserName.View());
	writer.Write(record.Time);
	writer.Write(record.bWithdrawn);
	writer.WriteString(record.Notes.View());
}

Result<> ReadWire(MemoryByteReader& reader, PancakeRecord& out_record, StringView)
{
	CR_TRY(ReadWireStackName(reader, out_record.Stack));
	CR_TRY(ReadWireStreamRoot(reader, out_record.Stream, "a pancake's stream"));
	CR_TRY(ReadWire(reader, out_record.Number, "a pancake's number"));
	CR_TRY(ReadWireVersion(reader, out_record.Version));
	CR_TRY(ReadWire(reader, out_record.Change, "a pancake's change"));
	CR_TRY(ReadWireString(reader, out_record.UserName, kMaxWireNameSize, "a pancake's user"));
	CR_TRY(ReadWire(reader, out_record.Time, "a pancake's time"));
	CR_TRY(ReadWireBool(reader, out_record.bWithdrawn, "whether a pancake is withdrawn"));
	CR_TRY(ReadWireString(reader, out_record.Notes, kMaxWireTextSize, "a pancake's notes"));

	return {};
}

void CreateStackRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Name.View());
	writer.WriteString(Stream.View());
}

Result<> CreateStackRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStackName(reader, Name));
	CR_TRY(ReadWireStreamRoot(reader, Stream, "the stack's stream"));

	return {};
}

void CreateStackResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Stack);
	writer.Write(bCreated);
}

Result<> CreateStackResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Stack, "the stack"));
	CR_TRY(ReadWireBool(reader, bCreated, "whether the stack was created"));

	return {};
}

void ListStacksRequest::Write(ByteWriter&) const {}

Result<> ListStacksRequest::Read(MemoryByteReader&)
{
	return {};
}

void ListStacksResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Stacks);
}

Result<> ListStacksResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Stacks, kMaxStackRecordsPerFrame, "stacks");
}

void PublishPancakeRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stack.View());
	writer.WriteString(Version.View());
	writer.Write(Change);
	writer.WriteString(Notes.View());
}

Result<> PublishPancakeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStackName(reader, Stack));
	CR_TRY(ReadWireVersion(reader, Version));
	CR_TRY(ReadWire(reader, Change, "the change to tag"));
	CR_TRY(ReadWireString(reader, Notes, kMaxWireTextSize, "the pancake's notes"));

	return {};
}

void PublishPancakeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Pancake);
	writer.Write(bPublished);
}

Result<> PublishPancakeResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Pancake, "the pancake"));
	CR_TRY(ReadWireBool(reader, bPublished, "whether the pancake was published"));

	return {};
}

void ListPancakesRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stack.View());
	writer.Write(MaxPancakes);
	writer.Write(NotesLimit);
	writer.Write(bIncludeWithdrawn);
}

Result<> ListPancakesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStackName(reader, Stack));
	CR_TRY(ReadWire(reader, MaxPancakes, "the most pancakes to list"));
	CR_TRY(ReadWire(reader, NotesLimit, "the most bytes of notes"));
	CR_TRY(ReadWireBool(reader, bIncludeWithdrawn, "whether to list withdrawn pancakes"));

	return {};
}

void ListPancakesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Pancakes);
}

Result<> ListPancakesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Pancakes, kMaxPancakeRecordsPerFrame, "pancakes");
}

void GetPancakeRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stack.View());
	writer.WriteString(Version.View());
}

Result<> GetPancakeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStackName(reader, Stack));
	CR_TRY(ReadWireOptionalVersion(reader, Version));

	return {};
}

void GetPancakeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Pancake);
}

Result<> GetPancakeResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Pancake, "the pancake");
}

void WithdrawPancakeRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Stack.View());
	writer.WriteString(Version.View());
	writer.Write(bWithdrawn);
}

Result<> WithdrawPancakeRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireStackName(reader, Stack));
	CR_TRY(ReadWireVersion(reader, Version));
	CR_TRY(ReadWireBool(reader, bWithdrawn, "whether to withdraw the pancake"));

	return {};
}

void WithdrawPancakeResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, Pancake);
}

Result<> WithdrawPancakeResponse::Read(MemoryByteReader& reader)
{
	return ReadWire(reader, Pancake, "the pancake");
}

} // namespace CR

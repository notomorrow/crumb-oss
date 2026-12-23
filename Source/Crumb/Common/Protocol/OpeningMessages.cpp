// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/OpeningMessages.hpp>

#include <Core/Format.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

static_assert(
	kMaxOpenedRecordsPerFrame * OpenFileEntry::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"An OpenFiles request with the most files at their largest must fit one frame");
static_assert(
	kMaxMoveFilesPerRequest * MoveFileEntry::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A MoveFiles request with the most moves at their largest must fit one frame");
static_assert(
	kMaxMoveFilesPerRequest * MovedFileRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A MoveFiles response with the most moves at their largest must fit one frame");

Result<> ReadPatterns(MemoryByteReader& reader, Array<String>& out_patterns)
{
	return ReadWireStrings(reader, out_patterns, kMaxPatternsPerRequest, ReadWireStreamPattern, "path patterns");
}

Result<> ReadSomePatterns(MemoryByteReader& reader, Array<String>& out_patterns, StringView message_name)
{
	CR_TRY(ReadPatterns(reader, out_patterns));

	if (out_patterns.IsEmpty())
	{
		return CR_MAKE_ERROR("A {} request names no files", message_name);
	}

	return {};
}

} // namespace

void WriteWire(ByteWriter& writer, const OpenFileEntry& entry)
{
	writer.WriteString(entry.StreamPath.View());
	writer.Write(entry.BaseChange);
	WriteWire(writer, entry.Type);
	writer.Write(entry.bTypeFromUser);
}

Result<> ReadWire(MemoryByteReader& reader, OpenFileEntry& out_entry, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_entry.StreamPath, field));
	CR_TRY(ReadWire(reader, out_entry.BaseChange, "a file's base change"));
	CR_TRY(ReadWire(reader, out_entry.Type, "a file's type"));
	CR_TRY(ReadWireBool(reader, out_entry.bTypeFromUser, "whether a file's type came from the user"));

	return {};
}

void OpenFilesRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	writer.Write(Action);
	WriteWireRecords(writer, Files);
}

Result<> OpenFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWireEnum(reader, Action, "the action"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "files to open"));

	if (Action != EFileAction::Add && Action != EFileAction::Edit && Action != EFileAction::Delete)
	{
		return CR_MAKE_ERROR("An OpenFiles request opens files for {}, where only Add, Edit and Delete are", Action);
	}

	if (Files.IsEmpty())
	{
		return CR_MAKE_ERROR("An OpenFiles request names no files");
	}

	return {};
}

void OpenFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> OpenFilesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "opened files");
}

void WriteWire(ByteWriter& writer, const MoveFileEntry& entry)
{
	writer.WriteString(entry.SourcePath.View());
	writer.Write(entry.SourceBaseChange);
	writer.WriteString(entry.TargetPath.View());
	WriteWire(writer, entry.Type);
	writer.Write(entry.bTypeFromUser);
}

Result<> ReadWire(MemoryByteReader& reader, MoveFileEntry& out_entry, StringView field)
{
	CR_TRY(ReadWireStreamPath(reader, out_entry.SourcePath, field));
	CR_TRY(ReadWire(reader, out_entry.SourceBaseChange, "a move's source base change"));
	CR_TRY(ReadWireStreamPath(reader, out_entry.TargetPath, "a move's target"));
	CR_TRY(ReadWire(reader, out_entry.Type, "a move's type"));
	CR_TRY(ReadWireBool(reader, out_entry.bTypeFromUser, "whether a move's type came from the user"));

	if (out_entry.SourcePath == out_entry.TargetPath)
	{
		return CR_MAKE_ERROR("A message moves {} onto itself", out_entry.SourcePath);
	}

	return {};
}

void MoveFilesRequest::Write(ByteWriter& writer) const
{
	writer.Write(Change);
	WriteWireRecords(writer, Files);
}

Result<> MoveFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWireRecords(reader, Files, kMaxMoveFilesPerRequest, "files to move"));

	if (Files.IsEmpty())
	{
		return CR_MAKE_ERROR("A MoveFiles request names no files");
	}

	return {};
}

void WriteWire(ByteWriter& writer, const MovedFileRecord& record)
{
	WriteWire(writer, record.Target);
	writer.Write(record.bSourceOpened);

	if (record.bSourceOpened)
	{
		WriteWire(writer, record.Source);
	}
}

Result<> ReadWire(MemoryByteReader& reader, MovedFileRecord& out_record, StringView field)
{
	CR_TRY(ReadWire(reader, out_record.Target, field));
	CR_TRY(ReadWireBool(reader, out_record.bSourceOpened, "whether a move's source is opened"));

	if (out_record.bSourceOpened)
	{
		CR_TRY(ReadWire(reader, out_record.Source, "a move's source"));
	}

	return {};
}

void MoveFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> MoveFilesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxMoveFilesPerRequest, "moved files");
}

void RevertFilesRequest::Write(ByteWriter& writer) const
{
	WriteWireStrings(writer, Patterns);
	writer.Write(bOnlyChange);
	writer.Write(Change);
}

Result<> RevertFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadSomePatterns(reader, Patterns, "RevertFiles"));
	CR_TRY(ReadWireBool(reader, bOnlyChange, "whether only one change is reverted"));
	CR_TRY(ReadWire(reader, Change, "the pending change"));

	return {};
}

void RevertFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Reverted);
}

Result<> RevertFilesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Reverted, kMaxOpenedRecordsPerFrame, "reverted files");
}

void ReopenFilesRequest::Write(ByteWriter& writer) const
{
	WriteWireStrings(writer, Patterns);
	writer.Write(bSetChange);
	writer.Write(Change);
	writer.Write(bSetType);
	WriteWire(writer, Type);
}

Result<> ReopenFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadSomePatterns(reader, Patterns, "ReopenFiles"));
	CR_TRY(ReadWireBool(reader, bSetChange, "whether the change is set"));
	CR_TRY(ReadWire(reader, Change, "the pending change"));
	CR_TRY(ReadWireBool(reader, bSetType, "whether the type is set"));
	CR_TRY(ReadWire(reader, Type, "the type"));

	if (!bSetChange && !bSetType)
	{
		return CR_MAKE_ERROR("A ReopenFiles request changes neither the pending change nor the type");
	}

	return {};
}

void ReopenFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> ReopenFilesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "reopened files");
}

void LockFilesRequest::Write(ByteWriter& writer) const
{
	WriteWireStrings(writer, Patterns);
}

Result<> LockFilesRequest::Read(MemoryByteReader& reader)
{
	return ReadSomePatterns(reader, Patterns, "LockFiles");
}

void LockFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> LockFilesResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "locked files");
}

void UnlockFilesRequest::Write(ByteWriter& writer) const
{
	WriteWireStrings(writer, Patterns);
	writer.Write(bForce);
}

Result<> UnlockFilesRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadSomePatterns(reader, Patterns, "UnlockFiles"));
	CR_TRY(ReadWireBool(reader, bForce, "whether other workspaces' locks are broken"));

	return {};
}

void UnlockFilesResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Unlocked);
	WriteWireRecords(writer, Broken);
}

Result<> UnlockFilesResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireRecords(reader, Unlocked, kMaxOpenedRecordsPerFrame, "unlocked files"));
	CR_TRY(ReadWireRecords(reader, Broken, kMaxOpenedRecordsPerFrame - Unlocked.Size(), "files whose lock was broken"));

	return {};
}

void ListOpenedRequest::Write(ByteWriter& writer) const
{
	WriteWireStrings(writer, Patterns);
	writer.Write(bAllWorkspaces);
	writer.Write(bOnlyChange);
	writer.Write(Change);
}

Result<> ListOpenedRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadPatterns(reader, Patterns));
	CR_TRY(ReadWireBool(reader, bAllWorkspaces, "whether every workspace is listed"));
	CR_TRY(ReadWireBool(reader, bOnlyChange, "whether only one change is listed"));
	CR_TRY(ReadWire(reader, Change, "the pending change"));

	return {};
}

void ListOpenedResponse::Write(ByteWriter& writer) const
{
	WriteWireRecords(writer, Files);
}

Result<> ListOpenedResponse::Read(MemoryByteReader& reader)
{
	return ReadWireRecords(reader, Files, kMaxOpenedRecordsPerFrame, "opened files");
}

} // namespace CR

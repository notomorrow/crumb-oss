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
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct OpenFileEntry
{
	static constexpr size_t kMinWireSize = 4 + 8 + kFileTypeWireSize + 1;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize;

public:
	String StreamPath;
	ChangeId BaseChange = {};
	FileType Type;
	bool bTypeFromUser = false;

public:
	bool operator==(const OpenFileEntry& other) const = default;
};

void WriteWire(ByteWriter& writer, const OpenFileEntry& entry);
Result<> ReadWire(MemoryByteReader& reader, OpenFileEntry& out_entry, StringView field);

struct OpenFilesRequest
{
	static constexpr EMessageType kType = EMessageType::OpenFiles;

	PendingChangeId Change = kDefaultPendingChange;
	EFileAction Action = EFileAction::Add;
	Array<OpenFileEntry> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct OpenFilesResponse
{
	static constexpr EMessageType kType = EMessageType::OpenFiles;

	Array<OpenedRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct MoveFileEntry
{
	static constexpr size_t kMinWireSize = 4 + 8 + 4 + kFileTypeWireSize + 1;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize + kMaxDepotPathSize;

	String SourcePath;
	ChangeId SourceBaseChange = {};
	String TargetPath;
	FileType Type;
	bool bTypeFromUser = false;

	bool operator==(const MoveFileEntry& other) const = default;
};

void WriteWire(ByteWriter& writer, const MoveFileEntry& entry);
Result<> ReadWire(MemoryByteReader& reader, MoveFileEntry& out_entry, StringView field);

struct MoveFilesRequest
{
	static constexpr EMessageType kType = EMessageType::MoveFiles;

	PendingChangeId Change = kDefaultPendingChange;
	Array<MoveFileEntry> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct MovedFileRecord
{
	static constexpr size_t kMinWireSize = OpenedRecord::kMinWireSize + 1;
	static constexpr size_t kMaxWireSize = OpenedRecord::kMaxWireSize + 1 + OpenedRecord::kMaxWireSize;

	OpenedRecord Target;
	bool bSourceOpened = false;
	OpenedRecord Source;

	bool operator==(const MovedFileRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const MovedFileRecord& record);
Result<> ReadWire(MemoryByteReader& reader, MovedFileRecord& out_record, StringView field);

struct MoveFilesResponse
{
	static constexpr EMessageType kType = EMessageType::MoveFiles;

	Array<MovedFileRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct RevertFilesRequest
{
	static constexpr EMessageType kType = EMessageType::RevertFiles;

	Array<String> Patterns;
	bool bOnlyChange = false;
	PendingChangeId Change = kDefaultPendingChange;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct RevertFilesResponse
{
	static constexpr EMessageType kType = EMessageType::RevertFiles;

	Array<OpenedRecord> Reverted;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ReopenFilesRequest
{
	static constexpr EMessageType kType = EMessageType::ReopenFiles;

	Array<String> Patterns;
	bool bSetChange = false;
	PendingChangeId Change = kDefaultPendingChange;
	bool bSetType = false;
	FileType Type;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ReopenFilesResponse
{
	static constexpr EMessageType kType = EMessageType::ReopenFiles;

	Array<OpenedRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct LockFilesRequest
{
	static constexpr EMessageType kType = EMessageType::LockFiles;

	Array<String> Patterns;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct LockFilesResponse
{
	static constexpr EMessageType kType = EMessageType::LockFiles;

	Array<OpenedRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UnlockFilesRequest
{
	static constexpr EMessageType kType = EMessageType::UnlockFiles;

	Array<String> Patterns;
	bool bForce = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UnlockFilesResponse
{
	static constexpr EMessageType kType = EMessageType::UnlockFiles;

	Array<OpenedRecord> Unlocked;
	Array<OpenedRecord> Broken;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListOpenedRequest
{
	static constexpr EMessageType kType = EMessageType::ListOpened;

	Array<String> Patterns;
	bool bAllWorkspaces = false;
	bool bOnlyChange = false;
	PendingChangeId Change = kDefaultPendingChange;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListOpenedResponse
{
	static constexpr EMessageType kType = EMessageType::ListOpened;

	Array<OpenedRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

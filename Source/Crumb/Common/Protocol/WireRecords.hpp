// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/ErrorCode.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

inline constexpr PendingChangeId kDefaultPendingChange = PendingChangeId(0);
inline constexpr ChangeId kHeadChange = ChangeId(~uint64(0));

inline constexpr size_t kFileTypeWireSize = 1 + 4 + 4;
inline constexpr size_t kMaxViewLines = 128;

struct FileRecord
{
	static constexpr size_t kMinWireSize = 4 + 8 + 8 + 1 + kFileTypeWireSize + ContentHash::kSize + 8;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize;

	String StreamPath;
	FileId File = {};
	ChangeId Change = {};
	EFileAction Action = EFileAction::Add;
	FileType Type;
	ContentHash ContentId;
	uint64 Size = 0;

	bool operator==(const FileRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const FileRecord& record);
Result<> ReadWire(MemoryByteReader& reader, FileRecord& out_record, StringView field);

struct ChangeRecord
{
	static constexpr size_t kMinWireSize = 8 + 8 + 4 + 4 + 4 + 8 + 4;
	static constexpr size_t kMaxWireSize =
		kMinWireSize + kMaxWireNameSize + kMaxWireNameSize + kMaxStreamRootSize + kMaxWireTextSize;

	ChangeId Change = {};
	UserId User = {};
	String UserName;
	String WorkspaceName;
	String Stream;
	uint64 Time = 0;
	String Description;

	bool operator==(const ChangeRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const ChangeRecord& record);

Result<> ReadWire(MemoryByteReader& reader, ChangeRecord& out_record, StringView field);

struct WorkspaceSpec
{
	static constexpr size_t kMinWireSize = 4 + 4 + 4 + 4 + 4;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxWireNameSize + kMaxWireNameSize + kMaxLocalPathSize + kMaxStreamRootSize + kMaxViewLines * (4 + kMaxViewLineSize);

	String Name;
	String Host;
	String Root;
	String Stream;
	Array<String> View;

	bool operator==(const WorkspaceSpec& other) const = default;
};

void WriteWire(ByteWriter& writer, const WorkspaceSpec& spec);
Result<> ReadWire(MemoryByteReader& reader, WorkspaceSpec& out_spec, StringView field);

struct WorkspaceRecord
{
	static constexpr size_t kMinWireSize = 8 + 8 + 4 + 8 + WorkspaceSpec::kMinWireSize;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxWireNameSize + WorkspaceSpec::kMaxWireSize - WorkspaceSpec::kMinWireSize;

	WorkspaceId Workspace = {};
	UserId Owner = {};
	String OwnerName;
	uint64 CreateTime = 0;
	WorkspaceSpec Spec;

	bool operator==(const WorkspaceRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const WorkspaceRecord& record);
Result<> ReadWire(MemoryByteReader& reader, WorkspaceRecord& out_record, StringView field);

struct OpenedRecord
{
	static constexpr size_t kMinWireSize = 4 + 8 + 4 + 4 + 8 + 1 + 8 + kFileTypeWireSize + 4 + 1 + 8 + 1 + 4 + 4 + 8 + 4 + 2;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize + kMaxWireNameSize + kMaxWireNameSize + kMaxDepotPathSize + kMaxWireNameSize + kMaxWireNameSize + kMaxDepotPathSize;

	String StreamPath;
	WorkspaceId Workspace = {};
	String WorkspaceName;
	String UserName;
	PendingChangeId Change = kDefaultPendingChange;
	EFileAction Action = EFileAction::Add;
	ChangeId BaseChange = {};
	FileType Type;
	String MoveSource;
	bool bLocked = false;
	ChangeId HeadChange = {};
	bool bNeedsResolve = false;
	String LockWorkspaceName;
	String LockUserName;
	uint64 LockTime = 0;
	String MoveTarget;
	EErrorCode Refusal = EErrorCode::None;

	bool operator==(const OpenedRecord& other) const = default;

	CR_FORCEINLINE bool IsRefused() const
	{
		return Refusal != EErrorCode::None;
	}
};

void WriteWire(ByteWriter& writer, const OpenedRecord& record);
Result<> ReadWire(MemoryByteReader& reader, OpenedRecord& out_record, StringView field);

struct PendingChangeRecord
{
	static constexpr size_t kMinWireSize = 8 + 8 + 4 + 4 + 8 + 4 + 4;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxWireNameSize + kMaxWireNameSize + kMaxWireTextSize;

	PendingChangeId Change = kDefaultPendingChange;
	WorkspaceId Workspace = {};
	String WorkspaceName;
	String UserName;
	uint64 CreateTime = 0;
	uint32 OpenedCount = 0;
	String Description;

	bool operator==(const PendingChangeRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const PendingChangeRecord& record);
Result<> ReadWire(MemoryByteReader& reader, PendingChangeRecord& out_record, StringView field);

struct RevisionRecord
{
	static constexpr size_t kMinWireSize = 4 + 8 + 1 + kFileTypeWireSize + ContentHash::kSize + 8 + 4 + 4 + 8 + 4 + 4 + 8;
	static constexpr size_t kMaxWireSize =
		kMinWireSize + kMaxWireNameSize + kMaxWireNameSize + kMaxWireTextSize + kMaxDepotPathSize;

	uint32 Revision = 0;
	ChangeId Change = {};
	EFileAction Action = EFileAction::Add;
	FileType Type;
	ContentHash ContentId;
	uint64 Size = 0;
	String UserName;
	String WorkspaceName;
	uint64 Time = 0;
	String Description;
	String SourcePath;
	ChangeId SourceChange = {};

	bool operator==(const RevisionRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const RevisionRecord& record);
Result<> ReadWire(MemoryByteReader& reader, RevisionRecord& out_record, StringView field);

struct ShelfRecord
{
	static constexpr size_t kMinWireSize = 8 + 8 + 4 + 4 + 4 + 8 + 4 + 8 + 4;
	static constexpr size_t kMaxWireSize =
		kMinWireSize + kMaxWireNameSize + kMaxWireNameSize + kMaxStreamRootSize + kMaxWireTextSize;

	PendingChangeId Change = kDefaultPendingChange;
	UserId Owner = {};
	String OwnerName;
	String WorkspaceName;
	String Stream;
	uint64 Time = 0;
	uint32 FileCount = 0;
	uint64 TotalBytes = 0;
	String Description;

	bool operator==(const ShelfRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const ShelfRecord& record);

Result<> ReadWire(MemoryByteReader& reader, ShelfRecord& out_record, StringView field);

struct ShelvedFileRecord
{
	static constexpr size_t kMinWireSize = 4 + 1 + 8 + kFileTypeWireSize + ContentHash::kSize + 8 + 4 + 4;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize + kMaxDepotPathSize + kMaxDepotPathSize;

	String StreamPath;
	EFileAction Action = EFileAction::Add;
	ChangeId BaseChange = {};
	FileType Type;
	ContentHash ContentId;
	uint64 Size = 0;
	String MoveSource;
	String MoveTarget;

	bool operator==(const ShelvedFileRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const ShelvedFileRecord& record);
Result<> ReadWire(MemoryByteReader& reader, ShelvedFileRecord& out_record, StringView field);

template <typename T>
void WriteWireRecords(ByteWriter& writer, const Array<T>& records)
{
	writer.Write(static_cast<uint32>(records.Size()));

	for (const T& record : records)
	{
		WriteWire(writer, record);
	}
}

template <typename T>
Result<> ReadWireRecords(MemoryByteReader& reader, Array<T>& out_records, size_t max_count, StringView field)
{
	CR_TRY_ASSIGN(const uint32 count, ReadWireCount(reader, max_count, T::kMinWireSize, field));
	out_records.Clear();
	out_records.Reserve(count);

	for (uint32 index = 0; index < count; ++index)
	{
		CR_TRY(ReadWire(reader, out_records.EmplaceBack(), field));
	}

	return {};
}

} // namespace CR

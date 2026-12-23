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

struct ListFilesRequest
{
	static constexpr EMessageType kType = EMessageType::ListFiles;

	String Stream;
	ChangeId Change = kHeadChange;

	Array<String> View;
	Array<String> Patterns;
	bool bIncludeDeleted = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListFilesResponse
{
	static constexpr EMessageType kType = EMessageType::ListFiles;

	ChangeId Change = {};
	Array<FileRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListChangedFilesRequest
{
	static constexpr EMessageType kType = EMessageType::ListChangedFiles;

	String Stream;

	ChangeId FromChange = {};
	ChangeId ToChange = kHeadChange;

	Array<String> View;
	Array<String> Patterns;
	bool bIncludeDeleted = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListChangedFilesResponse
{
	static constexpr EMessageType kType = EMessageType::ListChangedFiles;

	ChangeId ToChange = {};
	Array<FileRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListChangesRequest
{
	static constexpr EMessageType kType = EMessageType::ListChanges;

	String Stream;
	Array<String> Patterns;
	ChangeId UpTo = kHeadChange;
	uint32 MaxChanges = 0;
	uint32 DescriptionLimit = 0;
	String UserName;
	String WorkspaceName;
	String DescriptionFilter;
	uint64 AfterTime = 0;
	uint64 BeforeTime = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListChangesResponse
{
	static constexpr EMessageType kType = EMessageType::ListChanges;

	Array<ChangeRecord> Changes;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DescribeChangeRequest
{
	static constexpr EMessageType kType = EMessageType::DescribeChange;

	ChangeId Change = {};

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct DescribeChangeResponse
{
	static constexpr EMessageType kType = EMessageType::DescribeChange;

	ChangeRecord Change;
	Array<FileRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct FileLogRequest
{
	static constexpr EMessageType kType = EMessageType::FileLog;

	String Stream;
	String StreamPath;
	ChangeId UpTo = kHeadChange;
	uint32 MaxRevisions = 0;
	uint32 DescriptionLimit = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct FileLogResponse
{
	static constexpr EMessageType kType = EMessageType::FileLog;

	FileId File = {};
	Array<RevisionRecord> Revisions;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct RevisionQuery
{
	static constexpr size_t kMinWireSize = 4 + 8 + 4;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize;

	String StreamPath;
	ChangeId AtChange = kHeadChange;
	uint32 Number = 0;

	bool operator==(const RevisionQuery& other) const = default;
};

void WriteWire(ByteWriter& writer, const RevisionQuery& query);
Result<> ReadWire(MemoryByteReader& reader, RevisionQuery& out_query, StringView field);

struct ResolveRevisionsRequest
{
	static constexpr EMessageType kType = EMessageType::ResolveRevisions;

	String Stream;
	Array<RevisionQuery> Queries;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ResolveRevisionsResponse
{
	static constexpr EMessageType kType = EMessageType::ResolveRevisions;

	Array<FileRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UpdateChangeRequest
{
	static constexpr EMessageType kType = EMessageType::UpdateChange;

	ChangeId Change = {};
	String Description;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UpdateChangeResponse
{
	static constexpr EMessageType kType = EMessageType::UpdateChange;

	ChangeRecord Change;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

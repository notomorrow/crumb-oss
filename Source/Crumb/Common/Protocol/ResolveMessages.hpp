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
#include <Crumb/Common/Protocol/ResolveType.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct ScheduleResolveEntry
{
	static constexpr size_t kMinWireSize = 4 + 8;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize;

	String StreamPath;
	ChangeId HaveChange = {};

	bool operator==(const ScheduleResolveEntry& other) const = default;
};

void WriteWire(ByteWriter& writer, const ScheduleResolveEntry& entry);
Result<> ReadWire(MemoryByteReader& reader, ScheduleResolveEntry& out_entry, StringView field);

struct ScheduleResolveRequest
{
	static constexpr EMessageType kType = EMessageType::ScheduleResolve;

	Array<ScheduleResolveEntry> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ScheduleResolveResponse
{
	static constexpr EMessageType kType = EMessageType::ScheduleResolve;

	Array<OpenedRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ResolveFileEntry
{
	static constexpr size_t kMinWireSize = 4 + 8 + 1;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxDepotPathSize;

	String StreamPath;
	ChangeId NewBase = {};
	EResolveType How = EResolveType::Merged;

	bool operator==(const ResolveFileEntry& other) const = default;
};

void WriteWire(ByteWriter& writer, const ResolveFileEntry& entry);
Result<> ReadWire(MemoryByteReader& reader, ResolveFileEntry& out_entry, StringView field);

struct RecordResolveRequest
{
	static constexpr EMessageType kType = EMessageType::RecordResolve;

	Array<ResolveFileEntry> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct RecordResolveResponse
{
	static constexpr EMessageType kType = EMessageType::RecordResolve;

	Array<OpenedRecord> Files;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

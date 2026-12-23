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
#include <Crumb/Common/Depot/PancakeSpec.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireRecords.hpp>

namespace CR {

struct StackRecord
{
	static constexpr size_t kMinWireSize = 4 + 4 + 8 + 4 + 8;
	static constexpr size_t kMaxWireSize = kMinWireSize + kMaxPancakeNameSize + kMaxStreamRootSize + kMaxPancakeNameSize;

	String Name;
	String Stream;
	uint64 CreateTime = 0;
	String TopVersion;
	ChangeId TopChange = {};

	bool operator==(const StackRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const StackRecord& record);
Result<> ReadWire(MemoryByteReader& reader, StackRecord& out_record, StringView field);

struct PancakeRecord
{
	static constexpr size_t kMinWireSize = 4 + 4 + 4 + 4 + 8 + 4 + 8 + 1 + 4;
	static constexpr size_t kMaxWireSize =
		kMinWireSize + kMaxPancakeNameSize + kMaxStreamRootSize + kMaxPancakeNameSize + kMaxWireNameSize + kMaxWireTextSize;

	String Stack;
	String Stream;
	uint32 Number = 0;
	String Version;
	ChangeId Change = {};
	String UserName;
	uint64 Time = 0;
	bool bWithdrawn = false;
	String Notes;

	bool operator==(const PancakeRecord& other) const = default;
};

void WriteWire(ByteWriter& writer, const PancakeRecord& record);
Result<> ReadWire(MemoryByteReader& reader, PancakeRecord& out_record, StringView field);

static_assert(
	kMaxStackRecordsPerFrame * StackRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of StackRecords at their largest must fit");
static_assert(
	kMaxPancakeRecordsPerFrame * PancakeRecord::kMaxWireSize + kFrameHeadroom <= kMaxFramePayload,
	"A frame of PancakeRecords at their largest must fit");

struct CreateStackRequest
{
	static constexpr EMessageType kType = EMessageType::CreateStack;

	String Name;
	String Stream;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreateStackResponse
{
	static constexpr EMessageType kType = EMessageType::CreateStack;

	StackRecord Stack;
	bool bCreated = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListStacksRequest
{
	static constexpr EMessageType kType = EMessageType::ListStacks;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListStacksResponse
{
	static constexpr EMessageType kType = EMessageType::ListStacks;

	Array<StackRecord> Stacks;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct PublishPancakeRequest
{
	static constexpr EMessageType kType = EMessageType::PublishPancake;

	String Stack;
	String Version;
	ChangeId Change = {};
	String Notes;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct PublishPancakeResponse
{
	static constexpr EMessageType kType = EMessageType::PublishPancake;

	PancakeRecord Pancake;
	bool bPublished = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListPancakesRequest
{
	static constexpr EMessageType kType = EMessageType::ListPancakes;

	String Stack;
	uint32 MaxPancakes = 0;
	uint32 NotesLimit = 0;
	bool bIncludeWithdrawn = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct ListPancakesResponse
{
	static constexpr EMessageType kType = EMessageType::ListPancakes;

	Array<PancakeRecord> Pancakes;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetPancakeRequest
{
	static constexpr EMessageType kType = EMessageType::GetPancake;

	String Stack;
	String Version;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetPancakeResponse
{
	static constexpr EMessageType kType = EMessageType::GetPancake;

	PancakeRecord Pancake;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct WithdrawPancakeRequest
{
	static constexpr EMessageType kType = EMessageType::WithdrawPancake;

	String Stack;
	String Version;
	bool bWithdrawn = true;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct WithdrawPancakeResponse
{
	static constexpr EMessageType kType = EMessageType::WithdrawPancake;

	PancakeRecord Pancake;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

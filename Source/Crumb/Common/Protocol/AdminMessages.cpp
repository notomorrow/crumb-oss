// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/AdminMessages.hpp>

#include <Crumb/Common/Protocol/WireLimits.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

constexpr size_t kMaxCrumbVersionSize = 64;

} // namespace

void CreateDepotRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Name.View());
}

Result<> CreateDepotRequest::Read(MemoryByteReader& reader)
{
	return ReadWireName(reader, Name, "the depot name");
}

void CreateDepotResponse::Write(ByteWriter& writer) const
{
	writer.Write(Depot);
	writer.Write(MainStream);
	writer.WriteString(MainStreamRoot.View());
	writer.Write(bCreated);
}

Result<> CreateDepotResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Depot, "the depot id"));
	CR_TRY(ReadWire(reader, MainStream, "the main stream id"));
	CR_TRY(ReadWireStreamRoot(reader, MainStreamRoot, "the main stream root"));
	CR_TRY(ReadWireBool(reader, bCreated, "whether the depot was created"));

	return {};
}

void CreateUserRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Name.View());
	writer.WriteString(Password.View());
}

Result<> CreateUserRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireName(reader, Name, "the user name"));
	CR_TRY(ReadWireString(reader, Password, kMaxWireSecretSize, "the password"));

	return {};
}

void CreateUserResponse::Write(ByteWriter& writer) const
{
	writer.Write(User);
	writer.Write(bCreated);
}

Result<> CreateUserResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, User, "the user id"));
	CR_TRY(ReadWireBool(reader, bCreated, "whether the user was created"));

	return {};
}

void GetServerInfoRequest::Write(ByteWriter&) const {}

Result<> GetServerInfoRequest::Read(MemoryByteReader&)
{
	return {};
}

void GetServerInfoResponse::Write(ByteWriter& writer) const
{
	WriteWire(writer, ServerId);
	writer.WriteString(CrumbVersion.View());
	writer.Write(ProtocolVersion);
	writer.Write(ServerTime);
	writer.Write(LatestChange);
	writer.WriteString(UserName.View());
	writer.WriteString(WorkspaceName.View());
	WriteWireStrings(writer, Streams);
}

Result<> GetServerInfoResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, ServerId, "the server id"));
	CR_TRY(ReadWireString(reader, CrumbVersion, kMaxCrumbVersionSize, "the Crumb version"));
	CR_TRY(ReadWire(reader, ProtocolVersion, "the protocol version"));
	CR_TRY(ReadWire(reader, ServerTime, "the server time"));
	CR_TRY(ReadWire(reader, LatestChange, "the latest change"));
	CR_TRY(ReadWireString(reader, UserName, kMaxWireNameSize, "the user name"));
	CR_TRY(ReadWireString(reader, WorkspaceName, kMaxWireNameSize, "the workspace name"));
	CR_TRY(ReadWireStrings(reader, Streams, kMaxServerInfoStreams, ReadWireStreamRoot, "the stream roots"));

	return {};
}

} // namespace CR

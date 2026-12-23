// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/SessionMessages.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>
#include <Crumb/Common/Protocol/WireTypes.hpp>

namespace CR {

namespace {

constexpr size_t kMaxCrumbVersionSize = 64;

Result<> CheckVersionRange(uint32 newest, uint32 oldest, StringView side)
{
	if (oldest == 0 || oldest > newest)
	{
		return CR_MAKE_ERROR("The {} gives protocol versions {} to {}, which is not a range", side, oldest, newest);
	}

	return {};
}

} // namespace

void HelloRequest::Write(ByteWriter& writer) const
{
	writer.Write(ProtocolVersion);
	writer.Write(OldestProtocolVersion);
	writer.WriteString(CrumbVersion.View());
}

Result<> HelloRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, ProtocolVersion, "the protocol version"));
	CR_TRY(ReadWire(reader, OldestProtocolVersion, "the oldest protocol version"));
	CR_TRY(ReadWireString(reader, CrumbVersion, kMaxCrumbVersionSize, "the Crumb version"));

	return CheckVersionRange(ProtocolVersion, OldestProtocolVersion, "client");
}

void HelloResponse::Write(ByteWriter& writer) const
{
	writer.Write(ProtocolVersion);
	writer.Write(OldestProtocolVersion);
	writer.WriteString(CrumbVersion.View());
	WriteWire(writer, ServerId);
	writer.Write(ChunkMinSize);
	writer.Write(ChunkAverageSize);
	writer.Write(ChunkMaxSize);
	writer.Write(ChunkNormalizationLevel);
	writer.Write(ChunkGearSeed);
}

Result<> HelloResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, ProtocolVersion, "the protocol version"));
	CR_TRY(ReadWire(reader, OldestProtocolVersion, "the oldest protocol version"));
	CR_TRY(ReadWireString(reader, CrumbVersion, kMaxCrumbVersionSize, "the Crumb version"));
	CR_TRY(ReadWire(reader, ServerId, "the server id"));
	CR_TRY(ReadWire(reader, ChunkMinSize, "the minimum chunk size"));
	CR_TRY(ReadWire(reader, ChunkAverageSize, "the average chunk size"));
	CR_TRY(ReadWire(reader, ChunkMaxSize, "the maximum chunk size"));
	CR_TRY(ReadWire(reader, ChunkNormalizationLevel, "the chunk normalization level"));
	CR_TRY(ReadWire(reader, ChunkGearSeed, "the chunk gear seed"));

	return CheckVersionRange(ProtocolVersion, OldestProtocolVersion, "server");
}

Result<uint32, RemoteError> AgreeProtocolVersion(
	uint32 client_newest,
	uint32 client_oldest,
	uint32 server_newest,
	uint32 server_oldest)
{
	if (client_newest < server_oldest)
	{
		return RemoteError(
			EErrorCode::ProtocolVersion,
			Format(
				"The client speaks protocol {} to {} and the server {} to {}, so upgrade the client",
				client_oldest,
				client_newest,
				server_oldest,
				server_newest));
	}

	if (server_newest < client_oldest)
	{
		return RemoteError(
			EErrorCode::ProtocolVersion,
			Format(
				"The client speaks protocol {} to {} and the server {} to {}, so upgrade the server",
				client_oldest,
				client_newest,
				server_oldest,
				server_newest));
	}

	return client_newest < server_newest ? client_newest : server_newest;
}

void LoginRequest::Write(ByteWriter& writer) const
{
	writer.Write(Method);
	writer.WriteString(Token.View());
	writer.WriteString(UserName.View());
	writer.WriteString(Password.View());
}

Result<> LoginRequest::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWireEnum(reader, Method, "the login method"));
	CR_TRY(ReadWireString(reader, Token, kMaxWireSecretSize, "the token"));
	CR_TRY(ReadWireString(reader, UserName, kMaxWireNameSize, "the user name"));
	CR_TRY(ReadWireString(reader, Password, kMaxWireSecretSize, "the password"));

	return {};
}

void LoginResponse::Write(ByteWriter& writer) const
{
	writer.Write(User);
	writer.WriteString(UserName.View());
	writer.WriteString(Token.View());
	writer.Write(TokenExpiry);
}

Result<> LoginResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, User, "the user id"));
	CR_TRY(ReadWireString(reader, UserName, kMaxWireNameSize, "the user name"));
	CR_TRY(ReadWireString(reader, Token, kMaxWireSecretSize, "the token"));
	CR_TRY(ReadWire(reader, TokenExpiry, "the token expiry"));

	return {};
}

void LogoutRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(Token.View());
}

Result<> LogoutRequest::Read(MemoryByteReader& reader)
{
	return ReadWireString(reader, Token, kMaxWireSecretSize, "the token");
}

void LogoutResponse::Write(ByteWriter& writer) const
{
	writer.Write(bRevoked);
}

Result<> LogoutResponse::Read(MemoryByteReader& reader)
{
	return ReadWireBool(reader, bRevoked, "whether the token was revoked");
}

void UseWorkspaceRequest::Write(ByteWriter& writer) const
{
	writer.WriteString(WorkspaceName.View());
}

Result<> UseWorkspaceRequest::Read(MemoryByteReader& reader)
{
	return ReadWireName(reader, WorkspaceName, "the workspace name");
}

void UseWorkspaceResponse::Write(ByteWriter& writer) const
{
	writer.Write(Workspace);
	writer.Write(Stream);
	writer.WriteString(StreamRoot.View());
}

Result<> UseWorkspaceResponse::Read(MemoryByteReader& reader)
{
	CR_TRY(ReadWire(reader, Workspace, "the workspace id"));
	CR_TRY(ReadWire(reader, Stream, "the stream id"));
	CR_TRY(ReadWireStreamRoot(reader, StreamRoot, "the stream root"));

	return {};
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/CrumbVersion.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/RemoteError.hpp>

namespace CR {

inline constexpr uint32 kOldestProtocolVersion = kProtocolVersion;

struct HelloRequest
{
	static constexpr EMessageType kType = EMessageType::Hello;

	uint32 ProtocolVersion = kProtocolVersion;
	uint32 OldestProtocolVersion = kOldestProtocolVersion;
	String CrumbVersion = kCrumbVersion;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct HelloResponse
{
	static constexpr EMessageType kType = EMessageType::Hello;

	uint32 ProtocolVersion = kProtocolVersion;
	uint32 OldestProtocolVersion = kOldestProtocolVersion;
	String CrumbVersion = kCrumbVersion;
	UUID ServerId = UUID::Invalid();
	uint32 ChunkMinSize = 0;
	uint32 ChunkAverageSize = 0;
	uint32 ChunkMaxSize = 0;
	uint32 ChunkNormalizationLevel = 0;
	uint64 ChunkGearSeed = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

Result<uint32, RemoteError> AgreeProtocolVersion(
	uint32 client_newest,
	uint32 client_oldest,
	uint32 server_newest,
	uint32 server_oldest);

CR_DECLARE_ENUM_TYPED(ELoginMethod, uint8, Token = 0, Password = 1);

struct LoginRequest
{
	static constexpr EMessageType kType = EMessageType::Login;

	ELoginMethod Method = ELoginMethod::Token;
	String Token;
	String UserName;
	String Password;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct LoginResponse
{
	static constexpr EMessageType kType = EMessageType::Login;

	UserId User = {};
	String UserName;
	String Token;
	uint64 TokenExpiry = 0;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct LogoutRequest
{
	static constexpr EMessageType kType = EMessageType::Logout;

	String Token;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct LogoutResponse
{
	static constexpr EMessageType kType = EMessageType::Logout;

	bool bRevoked = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UseWorkspaceRequest
{
	static constexpr EMessageType kType = EMessageType::UseWorkspace;

	String WorkspaceName;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct UseWorkspaceResponse
{
	static constexpr EMessageType kType = EMessageType::UseWorkspace;

	WorkspaceId Workspace = {};
	StreamId Stream = {};
	String StreamRoot;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

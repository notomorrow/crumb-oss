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
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>

namespace CR {

struct CreateDepotRequest
{
	static constexpr EMessageType kType = EMessageType::CreateDepot;

	String Name;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreateDepotResponse
{
	static constexpr EMessageType kType = EMessageType::CreateDepot;

	DepotId Depot = {};
	StreamId MainStream = {};
	String MainStreamRoot;
	bool bCreated = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreateUserRequest
{
	static constexpr EMessageType kType = EMessageType::CreateUser;

	String Name;
	String Password;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct CreateUserResponse
{
	static constexpr EMessageType kType = EMessageType::CreateUser;

	UserId User = {};
	bool bCreated = false;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetServerInfoRequest
{
	static constexpr EMessageType kType = EMessageType::GetServerInfo;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

struct GetServerInfoResponse
{
	static constexpr EMessageType kType = EMessageType::GetServerInfo;

	UUID ServerId = UUID::Invalid();
	String CrumbVersion;

	uint32 ProtocolVersion = 0;
	uint64 ServerTime = 0;

	ChangeId LatestChange = {};
	String UserName;
	String WorkspaceName;
	Array<String> Streams;

	void Write(ByteWriter& writer) const;
	Result<> Read(MemoryByteReader& reader);
};

} // namespace CR

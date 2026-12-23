// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/UUID.hpp>

namespace CR {

class ServerState;

struct ServerSettings
{
	String Root;

	uint16 Port = 0;

	bool bLoopbackOnly = true;
	uint32 MaxConnections = 256;
	uint16 WebPort = 0;

	bool bWebLoopbackOnly = true;
	bool bWebRequireAuth = true;

	String WebDir;
};

class Server
{
public:
	static constexpr uint32 kDefaultIdleMilliseconds = 30 * 60 * 1000;

public:
	Server();
	~Server();

	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	Result<> Start(const ServerSettings& settings);
	void Stop();

	bool IsRunning() const;

	uint16 GetPort() const;
	uint16 GetWebPort() const;

	void SetIdleTimeout(uint32 milliseconds);

private:
	UniquePtr<ServerState> mpState;
	uint32 mIdleMilliseconds = kDefaultIdleMilliseconds;
};

struct ServerRootInfo
{
	UUID ServerId = UUID::Invalid();

	String AdminName;
	String AdminToken;
};

Result<ServerRootInfo> InitServerRoot(StringView root, StringView admin_name);

} // namespace CR

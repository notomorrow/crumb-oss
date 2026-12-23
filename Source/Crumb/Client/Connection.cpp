// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Connection.hpp>

#include <Core/Format.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Core/TextParsing.hpp>

namespace CR {

Result<ServerAddress> ParseServerAddress(StringView text)
{
	ServerAddress address;
	StringView host = text;
	StringView port_text;
	bool has_port = false;

	if (text.StartsWith("["))
	{
		const size_t close = text.Find(']');

		if (close == kInvalidIndex)
		{
			return CR_MAKE_ERROR("'{}' is not a server address: '[' has no ']'", text);
		}

		host = text.Substring(1, close - 1);
		const StringView rest = text.Substring(close + 1);

		if (!rest.IsEmpty())
		{
			if (!rest.StartsWith(":"))
			{
				return CR_MAKE_ERROR("'{}' is not a server address: only :port may follow ']'", text);
			}

			port_text = rest.Substring(1);
			has_port = true;
		}
	}
	else
	{
		const size_t colon = text.FindLast(':');

		if (colon != kInvalidIndex && text.Find(':') == colon)
		{
			host = text.Substring(0, colon);
			port_text = text.Substring(colon + 1);
			has_port = true;
		}
	}

	if (has_port)
	{
		uint32 port = 0;

		if (!ParseIntegerText(port_text, port) || port == 0 || port > 65535)
		{
			return CR_MAKE_ERROR("'{}' is not a server address: '{}' is not a port from 1 to 65535", text, port_text);
		}

		address.Port = static_cast<uint16>(port);
	}

	if (host.IsEmpty())
	{
		return CR_MAKE_ERROR("'{}' is not a server address: it names no host", text);
	}

	address.Host = host;

	return address;
}

ClientResult<Connection> Connection::Connect(StringView server)
{
	CR_TRY_ASSIGN(const ServerAddress address, ParseServerAddress(server));

	NetSocketTCP socket;
	Result<> connected = socket.ConnectToHost(address.Host.View(), address.Port);

	if (!connected)
	{
		return RemoteError(CR_MAKE_ERROR("Can't connect to the server at {}: {}", server, connected.error().Message()));
	}

	Connection connection;
	connection.mServer = server;
	connection.mpStream = MakeUnique<SocketFrameStream>(std::move(socket));

	const HelloRequest hello;
	CR_TRY_ASSIGN(const HelloResponse response, connection.Request<HelloResponse>(hello));
	CR_TRY_ASSIGN(
		connection.mProtocolVersion,
		AgreeProtocolVersion(
			hello.ProtocolVersion,
			hello.OldestProtocolVersion,
			response.ProtocolVersion,
			response.OldestProtocolVersion));

	ChunkerSettings settings;
	settings.MinSize = response.ChunkMinSize;
	settings.AverageSize = response.ChunkAverageSize;
	settings.MaxSize = response.ChunkMaxSize;
	settings.NormalizationLevel = response.ChunkNormalizationLevel;
	settings.GearSeed = response.ChunkGearSeed;

	Result<> valid = settings.Validate();

	if (!valid)
	{
		return RemoteError(CR_MAKE_ERROR("The server at {} sent chunker settings that can't be used: {}", server, valid.error().Message()));
	}

	connection.mChunkerSettings = settings;
	connection.mServerId = response.ServerId;

	return connection;
}

ClientResult<Connection> Connection::Open(StringView server, StringView token, StringView workspace_name)
{
	CR_TRY_ASSIGN(Connection connection, Connect(server));
	CR_TRY(connection.LoginWithToken(token));

	if (!workspace_name.IsEmpty())
	{
		CR_TRY(connection.UseWorkspace(workspace_name));
	}

	return connection;
}

ClientResult<LoginResponse> Connection::LoginWithToken(StringView token)
{
	LoginRequest request;
	request.Method = ELoginMethod::Token;
	request.Token = token;
	CR_TRY_ASSIGN(LoginResponse response, Request<LoginResponse>(request));
	mToken = token;
	mUserName = response.UserName;

	return response;
}

ClientResult<LoginResponse> Connection::LoginWithPassword(StringView user_name, StringView password)
{
	LoginRequest request;
	request.Method = ELoginMethod::Password;
	request.UserName = user_name;
	request.Password = password;
	CR_TRY_ASSIGN(LoginResponse response, Request<LoginResponse>(request));
	mToken = response.Token;
	mUserName = response.UserName;

	return response;
}

ClientResult<UseWorkspaceResponse> Connection::UseWorkspace(StringView workspace_name)
{
	UseWorkspaceRequest request;
	request.WorkspaceName = workspace_name;
	CR_TRY_ASSIGN(UseWorkspaceResponse response, Request<UseWorkspaceResponse>(request));
	mStreamRoot = response.StreamRoot;

	return response;
}

ClientResult<Connection> Connection::OpenAnother() const
{
	CR_TRY_ASSIGN(Connection other, Open(mServer.View(), mToken.View()));

	if (other.mServerId != mServerId)
	{
		return RemoteError(CR_MAKE_ERROR("The server at {} answered another connection with a different server id", mServer));
	}

	if (other.mChunkerSettings != mChunkerSettings)
	{
		return RemoteError(CR_MAKE_ERROR("The server at {} answered another connection with different chunker settings", mServer));
	}

	return other;
}

void Connection::Close()
{
	if (mpStream)
	{
		mpStream->Socket().Close();
		mpStream = nullptr;
	}
}

} // namespace CR

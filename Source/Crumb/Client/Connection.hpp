// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>
#include <Crumb/Common/Protocol/SocketFrameStream.hpp>

#include <utility>

namespace CR {

inline constexpr uint16 kDefaultServerPort = 2786;

struct ServerAddress
{
	String Host;
	uint16 Port = kDefaultServerPort;
};

Result<ServerAddress> ParseServerAddress(StringView text);

class Connection
{
public:
	Connection() = default;
	Connection(Connection&&) noexcept = default;
	Connection& operator=(Connection&&) noexcept = default;
	Connection(const Connection&) = delete;
	Connection& operator=(const Connection&) = delete;

	static ClientResult<Connection> Connect(StringView server);

	static ClientResult<Connection> Open(StringView server, StringView token, StringView workspace_name = {});
	ClientResult<Connection> OpenAnother() const;

	ClientResult<LoginResponse> LoginWithToken(StringView token);
	ClientResult<LoginResponse> LoginWithPassword(StringView user_name, StringView password);

	ClientResult<UseWorkspaceResponse> UseWorkspace(StringView workspace_name);

	template <IsMessage TResponse, IsMessage TRequest>
	ClientResult<TResponse> Request(const TRequest& request)
	{
		const uint64 request_id = NextRequestId();
		CR_TRY(Send(request_id, request));

		return Fail(ReceiveMessage<TResponse>(GetStream(), request_id));
	}

	template <IsMessage TResponse, IsMessage TRequest, typename F>
	ClientResult<size_t> RequestStream(const TRequest& request, F&& on_frame)
	{
		const uint64 request_id = NextRequestId();
		CR_TRY(Send(request_id, request));

		return Fail(ReceiveMessageStream<TResponse>(GetStream(), request_id, std::forward<F>(on_frame)));
	}

	template <IsMessage TRequest>
	ClientResult<> Send(uint64 request_id, const TRequest& request)
	{
		if (!IsOpen())
		{
			return RemoteError(Error(String("The connection to the server is closed")));
		}

		Result<> sent = SendMessage(GetStream(), request_id, request);

		if (!sent)
		{
			Close();

			return RemoteError(std::move(sent.error()));
		}

		return {};
	}

	CR_FORCEINLINE uint64 NextRequestId()
	{
		return ++mLastRequestId;
	}

	CR_FORCEINLINE FrameStream& GetStream()
	{
		return *mpStream;
	}

	CR_FORCEINLINE bool IsOpen() const
	{
		return static_cast<bool>(mpStream);
	}

	void Close();

	template <typename T>
	ClientResult<T> Fail(Result<T, RemoteError>&& result)
	{
		if (!result && !result.error().IsFromServer())
		{
			Close();
		}

		return std::move(result);
	}

	CR_FORCEINLINE StringView GetServer() const
	{
		return mServer.View();
	}

	CR_FORCEINLINE const ChunkerSettings& GetChunkerSettings() const
	{
		return mChunkerSettings;
	}

	CR_FORCEINLINE const UUID& GetServerId() const
	{
		return mServerId;
	}

	CR_FORCEINLINE uint32 GetProtocolVersion() const
	{
		return mProtocolVersion;
	}

	CR_FORCEINLINE StringView GetUserName() const
	{
		return mUserName.View();
	}

	CR_FORCEINLINE StringView GetToken() const
	{
		return mToken.View();
	}

	CR_FORCEINLINE StringView GetStreamRoot() const
	{
		return mStreamRoot.View();
	}

private:
	UniquePtr<SocketFrameStream> mpStream;

	String mServer;
	String mToken;
	String mUserName;
	String mStreamRoot;

	ChunkerSettings mChunkerSettings;
	UUID mServerId = UUID::Invalid();

	uint32 mProtocolVersion = 0;
	uint64 mLastRequestId = 0;
};

} // namespace CR

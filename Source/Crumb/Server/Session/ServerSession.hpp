// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Macros.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>
#include <Crumb/Server/Session/ServerSocketStream.hpp>

#include <atomic>

namespace CR {

class ChunkStore;
class Depot;
class TaskSystem;

struct ServerContext
{
	Depot* pDepot = nullptr;
	ChunkStore* pStore = nullptr;
	TaskSystem* pTasks = nullptr;
	const std::atomic<bool>* pStopping = nullptr;
	ChunkerSettings Chunker;
};

struct SessionWorkspace
{
	WorkspaceId Id = {};
	String Name;
	StreamId Stream = {};
	String StreamRoot;
};

class ServerSession
{
public:
	ServerSession(const ServerContext& context, NetSocketTCP socket, uint64 id, uint32 idle_milliseconds);

	ServerSession(const ServerSession&) = delete;
	ServerSession& operator=(const ServerSession&) = delete;

	void Run();

	CR_FORCEINLINE Depot& GetDepot() const
	{
		return *mContext.pDepot;
	}

	CR_FORCEINLINE ChunkStore& GetStore() const
	{
		return *mContext.pStore;
	}

	CR_FORCEINLINE TaskSystem* GetTasks() const
	{
		return mContext.pTasks;
	}

	CR_FORCEINLINE const ServerContext& GetContext() const
	{
		return mContext;
	}

	CR_FORCEINLINE ServerSocketStream& GetStream()
	{
		return mStream;
	}

	CR_FORCEINLINE bool IsStopping() const
	{
		return mContext.pStopping->load(std::memory_order_acquire);
	}

	CR_FORCEINLINE uint64 GetId() const
	{
		return mId;
	}

	CR_FORCEINLINE uint32 GetProtocolVersion() const
	{
		return mProtocolVersion;
	}

	CR_FORCEINLINE void SetProtocolVersion(uint32 version)
	{
		mProtocolVersion = version;
	}

	CR_FORCEINLINE bool IsAuthenticated() const
	{
		return mUser != UserId{};
	}

	CR_FORCEINLINE UserId GetUser() const
	{
		return mUser;
	}

	CR_FORCEINLINE StringView GetUserName() const
	{
		return mUserName.View();
	}

	CR_FORCEINLINE bool IsAdmin() const
	{
		return mbAdmin;
	}

	void SetUser(UserId user, StringView name, bool admin, StringView token = {});

	CR_FORCEINLINE const Optional<SessionWorkspace>& GetWorkspace() const
	{
		return mWorkspace;
	}

	CR_FORCEINLINE void BindWorkspace(SessionWorkspace workspace)
	{
		mWorkspace = std::move(workspace);
	}

	CR_FORCEINLINE void UnbindWorkspace()
	{
		mWorkspace.Unset();
	}

	CR_FORCEINLINE void CloseAfterReply()
	{
		mbCloseAfterReply = true;
	}

private:
	bool Serve(const Frame& request);

	void SendFailure(const Frame& request, const DepotError& error);

	ServerContext mContext;
	ServerSocketStream mStream;
	uint64 mId = 0;
	uint32 mIdleMilliseconds = 0;
	uint32 mProtocolVersion = 0;
	UserId mUser = {};
	String mUserName;
	String mLoginToken;
	Optional<ContentHash> mLoginTokenHash;
	bool mbAdmin = false;
	Optional<SessionWorkspace> mWorkspace;
	bool mbCloseAfterReply = false;
};

template <IsMessage T>
DepotResult<T> DecodeRequest(ServerSession& session, const Frame& request)
{
	Result<T> message = DecodeMessage<T>(request.Payload.ToByteView());

	if (!message.has_value())
	{
		session.CloseAfterReply();

		return DepotError(EErrorCode::InvalidArgument, String(message.error().Message()));
	}

	return std::move(*message);
}

} // namespace CR

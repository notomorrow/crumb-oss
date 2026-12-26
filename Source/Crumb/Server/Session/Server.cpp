// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/Server.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Core/Threads/Scheduler.hpp>
#include <Core/Threads/TaskSystem.hpp>
#include <Core/Threads/Thread.hpp>
#include <Crumb/Server/Depot/Depot.hpp>
#include <Crumb/Server/ServerLog.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Session/ServerSession.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>
#include <Crumb/Server/Web/HttpServer.hpp>
#include <Crumb/Server/Web/WebApi.hpp>

#include <algorithm>
#include <atomic>

namespace CR {

namespace {

constexpr uint32 kAcceptPollMilliseconds = 100;

constexpr int32 kListenBacklog = 64;

TaskSystemDesc MakeServerTaskSystemDesc()
{
	TaskSystemDesc desc;
	desc.NumForegroundWorkers = std::clamp(GetHardwareThreadCount(), 4u, 32u);
	desc.NumBackgroundWorkers = 1;
	desc.NumPriorityWorkers = 1;

	return desc;
}

class ConnectionThread final : public Thread<Scheduler>
{
public:
	ConnectionThread(const ServerContext& context, NetSocketTCP socket, uint64 id, uint32 idle_milliseconds)
		: Thread<Scheduler>(ThreadId("Connection", ThreadCategory::None)),
		  mSession(context, std::move(socket), id, idle_milliseconds)
	{
	}

	void ShutdownConnection()
	{
		mSession.GetStream().Shutdown();
	}

protected:
	void operator()() override
	{
		mSession.Run();
	}

private:
	ServerSession mSession;
};

} // namespace

class ServerState
{
public:
	class AcceptThread final : public Thread<Scheduler>
	{
	public:
		explicit AcceptThread(ServerState& state)
			: Thread<Scheduler>(ThreadId("ServerAccept", ThreadCategory::None)), mState(state)
		{
		}

	protected:
		void operator()() override
		{
			mState.AcceptLoop();
		}

	private:
		ServerState& mState;
	};

	Result<> Start(const ServerSettings& settings, uint32 idle_milliseconds)
	{
		mIdleMilliseconds = idle_milliseconds;
		mMaxConnections = settings.MaxConnections;
		const uint32 reader_count = std::clamp(GetHardwareThreadCount() * 2, 16u, 64u);
		CR_TRY(mDepot.Open(settings.Root.View(), reader_count));
		CR_TRY(mStore.Open(GetServerChunksFolder(settings.Root.View()).View(), reader_count));
		CR_TRY(Listen(settings));

		mTasks = MakeUnique<TaskSystem>(MakeServerTaskSystemDesc());
		mContext.pDepot = &mDepot;
		mContext.pStore = &mStore;
		mContext.pTasks = mTasks.Get();
		mContext.pStopping = &mbStopping;
		mAccept = MakeUnique<AcceptThread>(*this);
		mAccept->Start();

		if (settings.WebPort != 0 || !settings.WebDir.IsEmpty())
		{
			WebApiSettings api_settings;
			api_settings.bRequireAuth = settings.bWebRequireAuth;
			mWebApi = MakeUnique<WebApi>(mDepot, mStore, api_settings);
			HttpServerSettings web_settings;
			web_settings.Port = settings.WebPort;
			web_settings.bLoopbackOnly = settings.bWebLoopbackOnly;
			web_settings.StaticRoot = settings.WebDir;
			mHttpServer = MakeUnique<HttpServer>();
			CR_TRY(mHttpServer->Start(web_settings, [this](const HttpRequest& request, HttpResponseWriter& response) {
				return mWebApi->Handle(request, response);
			}));
		}

		gLogServer.Info(
			"The server for {} listens on port {}, server id {}",
			settings.Root.View(),
			mListener.GetLocalPort(),
			mDepot.GetServerId());

		return {};
	}

	uint16 GetPort() const
	{
		return mListener.GetLocalPort();
	}

	uint16 GetWebPort() const
	{
		return mHttpServer != nullptr ? mHttpServer->GetPort() : 0;
	}

	bool IsAccepting() const
	{
		return mAccept != nullptr && mAccept->IsRunning();
	}

	void Stop()
	{
		mbStopping.store(true, std::memory_order_release);

		if (mAccept != nullptr)
		{
			mAccept->Stop();
			mAccept->Join();
			mAccept = nullptr;
		}

		for (UniquePtr<ConnectionThread>& connection : mConnections)
		{
			connection->Stop();
			connection->ShutdownConnection();
		}

		for (UniquePtr<ConnectionThread>& connection : mConnections)
		{
			connection->Join();
		}

		mConnections.Clear();

		if (mHttpServer != nullptr)
		{
			mHttpServer->Stop();
			mHttpServer = nullptr;
		}

		mWebApi = nullptr;

		if (mTasks != nullptr)
		{
			mTasks->Stop();
			mTasks = nullptr;
		}

		mListener.Close();
		mStore.Close();
		mDepot.Close();
	}

private:
	Result<> Listen(const ServerSettings& settings)
	{
		if (settings.bLoopbackOnly)
		{
			return mListener.Listen(settings.Port, true, kListenBacklog);
		}

		Result<> dual = mListener.ListenIPv6(settings.Port, false, kListenBacklog);

		if (dual.has_value())
		{
			return {};
		}

		gLogServer.Warning("Listening over IPv6 failed, so the server takes IPv4 clients only: {}", dual.error().Message());

		return mListener.Listen(settings.Port, false, kListenBacklog);
	}

	void AcceptLoop()
	{
		while (!mbStopping.load(std::memory_order_acquire))
		{
			ReapFinished();
			Result<bool> waiting = mListener.WaitReadable(kAcceptPollMilliseconds);

			if (!waiting.has_value())
			{
				gLogServer.Error("The server stopped accepting connections: {}", waiting.error().Message());

				return;
			}

			if (!*waiting)
			{
				continue;
			}

			Result<NetSocketTCP> accepted = mListener.Accept();

			if (!accepted.has_value())
			{
				gLogServer.Warning("A connection couldn't be accepted: {}", accepted.error().Message());
				continue;
			}

			ReapFinished();

			if (mMaxConnections != 0 && mConnections.Size() >= mMaxConnections)
			{
				gLogServer.Warning(
					"Refused a connection because the server already serves {} connections",
					mConnections.Size());
				accepted->Close();
				continue;
			}

			const uint64 id = ++mNextConnection;
			gLogServer.Info("Connection {} opened", id);
			UniquePtr<ConnectionThread> connection =
				MakeUnique<ConnectionThread>(mContext, std::move(*accepted), id, mIdleMilliseconds);
			connection->Start();
			mConnections.PushBack(std::move(connection));
		}
	}

	void ReapFinished()
	{
		for (size_t index = 0; index < mConnections.Size();)
		{
			if (mConnections[index]->IsRunning())
			{
				++index;
				continue;
			}

			mConnections[index]->Join();
			mConnections[index] = std::move(mConnections.Back());
			mConnections.PopBack();
		}
	}

	Depot mDepot;
	ChunkStore mStore;
	UniquePtr<WebApi> mWebApi;
	UniquePtr<HttpServer> mHttpServer;
	UniquePtr<TaskSystem> mTasks;
	NetSocketTCP mListener;
	std::atomic<bool> mbStopping = false;
	ServerContext mContext;
	UniquePtr<AcceptThread> mAccept;
	Array<UniquePtr<ConnectionThread>> mConnections;
	uint64 mNextConnection = 0;
	uint32 mIdleMilliseconds = 0;
	uint32 mMaxConnections = 0;
};

Server::Server() = default;

Server::~Server()
{
	Stop();
}

Result<> Server::Start(const ServerSettings& settings)
{
	if (mpState != nullptr)
	{
		return CR_MAKE_ERROR("The server is already running");
	}

	mpState = MakeUnique<ServerState>();
	Result<> started = mpState->Start(settings, mIdleMilliseconds);

	if (!started.has_value())
	{
		mpState->Stop();
		mpState = nullptr;
	}

	return started;
}

uint16 Server::GetPort() const
{
	return mpState != nullptr ? mpState->GetPort() : 0;
}

uint16 Server::GetWebPort() const
{
	return mpState != nullptr ? mpState->GetWebPort() : 0;
}

bool Server::IsRunning() const
{
	return mpState != nullptr && mpState->IsAccepting();
}

void Server::Stop()
{
	if (mpState == nullptr)
	{
		return;
	}

	mpState->Stop();
	mpState = nullptr;
	gLogServer.Info("The server stopped");
}

void Server::SetIdleTimeout(uint32 milliseconds)
{
	mIdleMilliseconds = milliseconds;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Daemon/ServeApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/Logging/Logger.hpp>
#include <Core/Macros.hpp>
#include <Core/Threads/Thread.hpp>
#include <Crumb/Daemon/DaemonLog.hpp>
#include <Crumb/Daemon/DaemonRoot.hpp>
#include <Crumb/Server/Session/Server.hpp>

#include <atomic>
#include <csignal>

#if CR_PLATFORM_WINDOWS
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <windows.h>
#endif

namespace CR::Daemon {

namespace {


constexpr uint16 kDefaultServerPort = 2786;


constexpr uint32 kSignalPollMilliseconds = 100;

Arg<String> gArgServeRoot("ServeApplet.Root", "", "The server root to serve");
Arg<uint16> gArgServePort("ServeApplet.Port", kDefaultServerPort, "The TCP port to listen on");
Arg<uint16> gArgServeWebPort("ServeApplet.WebPort", 0, "The loopback HTTP port for the read-only web API, or 0 to disable");
Arg<String> gArgServeWebDir("ServeApplet.WebDir", "", "Optional folder of static frontend files to serve from the web port");
Arg<bool> gArgServeWebNoAuth("ServeApplet.WebNoAuth", false, "Disable token authentication on the web API");

std::atomic<bool> gStopSignalled = false;
std::atomic<uint16> gServingPort = 0;

static_assert(std::atomic<bool>::is_always_lock_free, "A signal handler may only touch a lock-free atomic");

extern "C" void HandleStopSignal(int)
{
	gStopSignalled.store(true, std::memory_order_relaxed);
}

#if CR_PLATFORM_WINDOWS
BOOL WINAPI HandleConsoleControl(DWORD control)
{
	switch (control)
	{
	case CTRL_C_EVENT:
	case CTRL_BREAK_EVENT:
	case CTRL_CLOSE_EVENT:
	case CTRL_LOGOFF_EVENT:
	case CTRL_SHUTDOWN_EVENT:
		gStopSignalled.store(true, std::memory_order_relaxed);

		return TRUE;
	default:
		return FALSE;
	}
}
#endif


class ScopedStopSignalHandlers
{
public:
	ScopedStopSignalHandlers()
	{
#if CR_PLATFORM_WINDOWS
		mbConsoleRegistered = SetConsoleCtrlHandler(&HandleConsoleControl, TRUE) != 0;
		mPreviousTerminate = std::signal(SIGTERM, &HandleStopSignal);
#else
		struct sigaction action{};
		action.sa_handler = &HandleStopSignal;
		sigemptyset(&action.sa_mask);
		mbInterruptInstalled = sigaction(SIGINT, &action, &mPreviousInterrupt) == 0;
		mbTerminateInstalled = sigaction(SIGTERM, &action, &mPreviousTerminate) == 0;
#endif
	}

	~ScopedStopSignalHandlers()
	{
#if CR_PLATFORM_WINDOWS
		if (mbConsoleRegistered)
		{
			(void)SetConsoleCtrlHandler(&HandleConsoleControl, FALSE);
		}

		if (mPreviousTerminate != SIG_ERR)
		{
			(void)std::signal(SIGTERM, mPreviousTerminate);
		}
#else
		if (mbInterruptInstalled)
		{
			(void)sigaction(SIGINT, &mPreviousInterrupt, nullptr);
		}

		if (mbTerminateInstalled)
		{
			(void)sigaction(SIGTERM, &mPreviousTerminate, nullptr);
		}
#endif
	}

private:
#if CR_PLATFORM_WINDOWS
	bool mbConsoleRegistered = false;
	void (*mPreviousTerminate)(int) = SIG_ERR;
#else
	bool mbInterruptInstalled = false;
	bool mbTerminateInstalled = false;
	struct sigaction mPreviousInterrupt{};
	struct sigaction mPreviousTerminate{};
#endif
};

} // namespace

Result<void> ServeApplet::Run()
{
	CR_TRY(CheckPositionalWordCount(0, "serve -Root <folder> [-Port <port>] [-WebPort <port>] [-WebDir <folder>] [-WebNoAuth]"));

	if (gArgServeRoot.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("crumbd serve needs -Root <folder>");
	}

	if (!gArgServeWebDir.Get().IsEmpty() && gArgServeWebPort.Get() == 0)
	{
		return CR_MAKE_ERROR("crumbd serve -WebDir needs -WebPort <port>");
	}

	gStopSignalled.store(false, std::memory_order_relaxed);
	const ScopedStopSignalHandlers handlers;
	const ScopedLogThread log_thread;

	ServerSettings settings;
	settings.Root = gArgServeRoot.Get();
	settings.Port = gArgServePort.Get();
	settings.WebPort = gArgServeWebPort.Get();
	settings.WebDir = gArgServeWebDir.Get();
	settings.bWebRequireAuth = !gArgServeWebNoAuth.Get();

	Server server;
	Result<> started = server.Start(settings);

	if (started.has_value())
	{
		gLogDaemon.Info("Serving {} on port {} until SIGINT or SIGTERM", settings.Root.View(), server.GetPort());

		if (server.GetWebPort() != 0)
		{
			gLogDaemon.Info("Web API listening on 127.0.0.1:{}", server.GetWebPort());
		}

		gServingPort.store(server.GetPort(), std::memory_order_release);

		while (!gStopSignalled.load(std::memory_order_relaxed) && server.IsRunning())
		{
			ThreadSleep(kSignalPollMilliseconds);
		}

		gLogDaemon.Info("Stopping the server");
		gServingPort.store(0, std::memory_order_release);
		server.Stop();
	}

	return started;
}

uint16 GetServingPort()
{
	return gServingPort.load(std::memory_order_acquire);
}

CR_DEFINE_APPLET(ServeApplet)

} // namespace CR::Daemon

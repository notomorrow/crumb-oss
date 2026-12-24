// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Logging/LogChannel.hpp>
#include <Core/Logging/LogChannels.hpp>
#include <Core/Logging/LoggerFwd.hpp>
#include <Core/Threads/ThreadId.hpp>

namespace CR {

StringView LogLevelToString(ELogLevel level);

struct LogRecord
{
	ELogLevel Level = ELogLevel::Info;
	const LogChannelBase* pChannel = nullptr;
	ThreadId Thread;
	uint64 Timestamp = 0;

	const char* pFile = nullptr;
	int32 Line = 0;

	bool bFatal = false;

	StringView Message;
};

void AppendLogLine(const LogRecord& record, String& out_line);

using LogRedirectFn = bool (*)(void* context, const LogRecord& record);

class Logger
{
public:
	static Logger& GetInstance();

	Logger() = default;

	Logger(const Logger&) = delete;
	Logger& operator=(const Logger&) = delete;

	int32 AddRedirect(Span<const LogChannelBase* const> channels, void* context, LogRedirectFn write_fn);
	void RemoveRedirect(int32 id);

	void SetChannelLevel(LogChannelBase& channel, ELogLevel level);

	void Log(const LogRecord& record);
	[[noreturn]] void LogFatal(const LogRecord& record);

	/// Writes the default output on a thread of its own from here on, so logging never waits for whoever reads it.
	void StartThread();

	/// Writes what is waiting and goes back to writing on the thread that logs. If nothing reads the output, it gives up
	/// after a second and leaves the thread as it is.
	void StopThread();

	/// Waits until the log's thread has written every line so far, for a second at most.
	void Flush();
};

/// Keeps the log on its own thread while it lives, for a program whose threads must not wait for whoever reads its log.
class ScopedLogThread
{
public:
	ScopedLogThread()
	{
		Logger::GetInstance().StartThread();
	}

	ScopedLogThread(const ScopedLogThread&) = delete;
	ScopedLogThread& operator=(const ScopedLogThread&) = delete;

	~ScopedLogThread()
	{
		Logger::GetInstance().StopThread();
	}
};

} // namespace CR

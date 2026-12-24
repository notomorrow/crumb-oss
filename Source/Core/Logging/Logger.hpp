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
public:
	LogRecord() = default;
	LogRecord(const LogChannelBase& channel, ELogLevel level, const char* filename, int32 line_number, StringView message, bool fatal);

public:
	
	ELogLevel Level = ELogLevel::Info;
	const LogChannelBase* pChannel = nullptr;
	ThreadId Thread;
	uint64 Timestamp = 0;

	const char* pFileName = nullptr;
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
};

} // namespace CR

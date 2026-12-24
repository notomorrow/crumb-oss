// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Logging/Logger.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Logging/LogWriter.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Time.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>

#if CR_PLATFORM_WINDOWS
#	include <io.h>
#else
#	include <unistd.h>
#endif

namespace CR {

namespace {

constexpr size_t kMaxWaitingLogBytes = 1024 * 1024;
constexpr uint32 kLogFlushMilliseconds = 1000;

struct LogRedirect
{
	int32 Id = 0;
	Array<const LogChannelBase*> Channels;
	void* pContext = nullptr;
	LogRedirectFn pWriteFn = nullptr;
};

/// Writes to standard error past its stream, whose lock a blocked write would otherwise hold when the process exits.
void WriteToErrorDescriptor(void*, StringView text)
{
#if CR_PLATFORM_WINDOWS
	const int descriptor = _fileno(stderr);
#else
	const int descriptor = STDERR_FILENO;
#endif

	if (descriptor < 0)
	{
		return;
	}

	while (!text.IsEmpty())
	{
#if CR_PLATFORM_WINDOWS
		const auto written = _write(descriptor, text.Data(), static_cast<unsigned int>(text.Size()));
#else
		const auto written = write(descriptor, text.Data(), text.Size());
#endif

		if (written < 0 && errno == EINTR)
		{
			continue;
		}

		if (written <= 0)
		{
			return;
		}

		text = text.Substring(static_cast<size_t>(written));
	}
}

struct LoggerState
{
	SpinLock Lock;
	Array<LogRedirect> Redirects;
	int32 NextRedirectId = 1;
	LogWriter Writer{&WriteToErrorDescriptor, nullptr, kMaxWaitingLogBytes};
	bool bOnThread = false;
};

LoggerState& GetLoggerState()
{
	static LoggerState* sState = new LoggerState();

	return *sState;
}

bool RedirectMatches(const LogRedirect& redirect, const LogChannelBase* channel)
{
	if (redirect.Channels.IsEmpty())
	{
		return true;
	}

	for (const LogChannelBase* target : redirect.Channels)
	{
		for (const LogChannelBase* current = channel; current != nullptr; current = current->pParentChannel)
		{
			if (current == target)
			{
				return true;
			}
		}
	}

	return false;
}

bool WriteToRedirects(const LoggerState& state, const LogRecord& record)
{
	bool write_default = true;

	for (const LogRedirect& redirect : state.Redirects)
	{
		if (RedirectMatches(redirect, record.pChannel))
		{
			if (!redirect.pWriteFn(redirect.pContext, record))
			{
				write_default = false;
			}
		}
	}

	return write_default;
}

void EmitRecord(const LogRecord& record)
{
	String line;
	AppendLogLine(record, line);
	line.PushBack('\n');

	{
		LoggerState& state = GetLoggerState();
		UniqueLock lock(state.Lock);

		if (!WriteToRedirects(state, record))
		{
			return;
		}

		if (state.bOnThread)
		{
			state.Writer.Add(line.View(), record.bFatal);

			return;
		}
	}

	File& stream = File::StandardError();
	File::Lock file_lock(stream);
	(void)stream.Write(line.View());
	(void)stream.Flush();
}

LogRecord MakeRecord(
	const LogChannelBase& channel,
	ELogLevel level,
	const char* file_name,
	int32 line_number,
	StringView message,
	bool fatal)
{
	LogRecord record;
	record.Level = level;
	record.pChannel = &channel;
	record.Thread = CurrentThreadId();
	record.Timestamp = NowMilliseconds();
	record.pFile = file_name;
	record.Line = line_number;
	record.bFatal = fatal;
	record.Message = message;

	return record;
}

} // namespace

StringView LogLevelToString(ELogLevel level)
{
	switch (level)
	{
	case ELogLevel::Off:
		return "OFF";
	case ELogLevel::Error:
		return "ERR";
	case ELogLevel::Warning:
		return "WRN";
	case ELogLevel::Info:
		return "INF";
	case ELogLevel::Verbose:
		return "VRB";
	case ELogLevel::Debug:
		return "DBG";
	}

	return "UNK";
}

void AppendLogLine(const LogRecord& record, String& out_line)
{
	const StringView channel_name = record.pChannel != nullptr ? record.pChannel->Name : StringView("Log");
	const StringView level_name = record.bFatal ? StringView("FTL") : LogLevelToString(record.Level);

	out_line.Append(Format("[{}][{}] {}", level_name, channel_name, record.Message).View());
}

Logger& GetLogger()
{
	return Logger::GetInstance();
}

Logger& Logger::GetInstance()
{
	static Logger sLogger;

	return sLogger;
}

int32 Logger::AddRedirect(Span<const LogChannelBase* const> channels, void* context, LogRedirectFn write_fn)
{
	LoggerState& state = GetLoggerState();
	UniqueLock lock(state.Lock);

	LogRedirect redirect;
	redirect.Id = state.NextRedirectId++;
	redirect.pContext = context;
	redirect.pWriteFn = write_fn;

	for (const LogChannelBase* channel : channels)
	{
		redirect.Channels.PushBack(channel);
	}

	const int32 id = redirect.Id;
	state.Redirects.PushBack(std::move(redirect));

	return id;
}

void Logger::RemoveRedirect(int32 id)
{
	LoggerState& state = GetLoggerState();
	UniqueLock lock(state.Lock);

	for (size_t index = 0; index < state.Redirects.Size(); ++index)
	{
		if (state.Redirects[index].Id == id)
		{
			state.Redirects.EraseAt(index);

			return;
		}
	}
}

void Logger::SetChannelLevel(LogChannelBase& channel, ELogLevel level)
{
	channel.SetLevel(level);
}

void Logger::Log(const LogRecord& record)
{
	EmitRecord(record);
}

void Logger::LogFatal(const LogRecord& record)
{
	EmitRecord(record);
	Flush();
	std::abort();
}

void Logger::StartThread()
{
	LoggerState& state = GetLoggerState();
	UniqueLock lock(state.Lock);

	if (!state.bOnThread)
	{
		state.bOnThread = state.Writer.Start();
	}
}

void Logger::StopThread()
{
	LoggerState& state = GetLoggerState();

	if (!state.Writer.Flush(kLogFlushMilliseconds))
	{
		return;
	}

	{
		UniqueLock lock(state.Lock);

		if (!state.bOnThread)
		{
			return;
		}

		state.bOnThread = false;
	}

	state.Writer.Stop();
	state.Writer.Join();
}

void Logger::Flush()
{
	(void)GetLoggerState().Writer.Flush(kLogFlushMilliseconds);
}

void LogFormatted(
	const LogChannelBase& channel,
	ELogLevel level,
	const char* file_name,
	int32 line_number,
	StringView format,
	std::format_args args)
{
	const std::string formatted = std::vformat(std::string_view(format.Data(), format.Size()), args);
	const LogRecord record = MakeRecord(
		channel,
		level,
		file_name,
		line_number,
		StringView(formatted.data(), formatted.size()),
		false);

	Logger::GetInstance().Log(record);
}

void LogFatalFormatted(
	const LogChannelBase& channel,
	const char* file_name,
	int32 line_number,
	StringView format,
	std::format_args args)
{
	const std::string formatted = std::vformat(std::string_view(format.Data(), format.Size()), args);
	const LogRecord record = MakeRecord(
		channel,
		ELogLevel::Error,
		file_name,
		line_number,
		StringView(formatted.data(), formatted.size()),
		true);

	Logger::GetInstance().LogFatal(record);
}

} // namespace CR

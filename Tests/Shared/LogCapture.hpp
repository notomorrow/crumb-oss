// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Logging/Logger.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>

#include <initializer_list>

namespace CR {

struct CapturedLogRecord
{
	ELogLevel Level = ELogLevel::Info;
	const LogChannelBase* pChannel = nullptr;
	ThreadId Thread;
	uint64 Timestamp = 0;
	const char* pFile = nullptr;
	int32 Line = 0;
	bool bFatal = false;
	String Message;

	LogRecord View() const
	{
		LogRecord record;
		record.Level = Level;
		record.pChannel = pChannel;
		record.Thread = Thread;
		record.Timestamp = Timestamp;
		record.pFileName = pFile;
		record.Line = Line;
		record.bFatal = bFatal;
		record.Message = Message.View();

		return record;
	}
};

class ScopedLogCapture
{
public:
	explicit ScopedLogCapture(std::initializer_list<const LogChannelBase*> channels)
	{
		for (const LogChannelBase* channel : channels)
		{
			mChannels.PushBack(channel);
		}

		mId = GetLogger().AddRedirect(
			Span<const LogChannelBase* const>(mChannels.Data(), mChannels.Size()),
			this,
			&ScopedLogCapture::Capture);
	}

	ScopedLogCapture(const ScopedLogCapture&) = delete;
	ScopedLogCapture& operator=(const ScopedLogCapture&) = delete;

	~ScopedLogCapture()
	{
		GetLogger().RemoveRedirect(mId);
	}

	Array<CapturedLogRecord> GetRecords()
	{
		SharedLock lock(mLock);

		return mRecords;
	}

	Array<String> GetMessages()
	{
		Array<String> messages;

		for (const CapturedLogRecord& record : GetRecords())
		{
			messages.PushBack(record.Message);
		}

		return messages;
	}

private:
	static bool Capture(void* context, const LogRecord& record)
	{
		ScopedLogCapture& capture = *static_cast<ScopedLogCapture*>(context);
		UniqueLock lock(capture.mLock);
		capture.mRecords.PushBack(
			CapturedLogRecord{
				record.Level,
				record.pChannel,
				record.Thread,
				record.Timestamp,
				record.pFileName,
				record.Line,
				record.bFatal,
				record.Message});

		return false;
	}

	Array<const LogChannelBase*> mChannels;
	SpinLock mLock;
	Array<CapturedLogRecord> mRecords;
	int32 mId = -1;
};

} // namespace CR

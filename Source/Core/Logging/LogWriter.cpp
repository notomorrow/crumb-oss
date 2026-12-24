// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Logging/LogWriter.hpp>

#include <Core/Atomic.hpp>
#include <Core/Format.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Time.hpp>

#include <utility>

namespace CR {

LogWriter::LogWriter(LogOutputFn output_fn, void* context, size_t max_bytes)
	: Thread<Scheduler>(ThreadId("Log", ThreadCategory::None)),
	  mpOutputFn(output_fn),
	  mpContext(context),
	  mMaxBytes(max_bytes)
{
}

void LogWriter::Add(StringView line, bool must_keep)
{
	bool was_empty = false;

	{
		UniqueLock lock(mLock);
		was_empty = mWaiting.IsEmpty() && mDroppedLines == 0;

		if (!must_keep && (mDroppedLines > 0 || mWaiting.Size() + line.Size() > mMaxBytes))
		{
			++mDroppedLines;
		}
		else
		{
			mWaiting.Append(line);
		}
	}

	if (was_empty)
	{
		mWake.Release();
	}
}

bool LogWriter::Flush(uint32 timeout_ms)
{
	const uint64 deadline = NowMonotonicMilliseconds() + timeout_ms;

	while (!IsIdle())
	{
		if (NowMonotonicMilliseconds() >= deadline)
		{
			return false;
		}

		ThreadSleep(1);
	}

	return true;
}

void LogWriter::Stop()
{
	Thread<Scheduler>::Stop();
	mWake.Release();
}

void LogWriter::operator()()
{
	while (true)
	{
		const bool is_stopping = IsStopping();

		if (WriteWaitingLines())
		{
			continue;
		}

		if (is_stopping)
		{
			break;
		}

		(void)mWake.TryAcquireFor(kAtomicWaitForever);
	}
}

bool LogWriter::WriteWaitingLines()
{
	String text;
	uint64 dropped_lines = 0;

	{
		UniqueLock lock(mLock);

		if (mWaiting.IsEmpty() && mDroppedLines == 0)
		{
			return false;
		}

		text = std::exchange(mWaiting, String());
		dropped_lines = std::exchange(mDroppedLines, 0);
		mbWriting = true;
	}

	if (dropped_lines > 0)
	{
		text.Append(
			Format("[WRN][Log] {} log lines were dropped, as nothing read the log fast enough\n", dropped_lines).View());
	}

	mpOutputFn(mpContext, text.View());

	UniqueLock lock(mLock);
	mbWriting = false;

	return true;
}

bool LogWriter::IsIdle()
{
	if (!mLock.TryLockWriter())
	{
		return false;
	}

	const bool is_idle = mWaiting.IsEmpty() && mDroppedLines == 0 && !mbWriting;
	mLock.UnlockWriter();

	return is_idle;
}

} // namespace CR

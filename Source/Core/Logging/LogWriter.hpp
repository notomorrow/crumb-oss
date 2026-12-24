// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Threads/CountingSemaphore.hpp>
#include <Core/Threads/Scheduler.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Types.hpp>

namespace CR {

using LogOutputFn = void (*)(void* context, StringView text);

/// Writes log lines on a thread of its own, so adding one never waits for the output, however long that blocks. Once
/// max_bytes of lines are waiting, new ones are dropped and counted, and a line says how many when writing goes on.
class LogWriter final : public Thread<Scheduler>
{
public:
	LogWriter(LogOutputFn output_fn, void* context, size_t max_bytes);

	/// Adds a line, which ends in its line break. One that must be kept goes in even when the rest are being dropped.
	void Add(StringView line, bool must_keep = false);

	/// Waits until every line added so far is written, and returns false if that takes longer than the timeout.
	bool Flush(uint32 timeout_ms);

	/// Asks the thread to end once it has written what is waiting. Join waits for that, so Flush first if it may block.
	void Stop() override;

protected:
	void operator()() override;

private:
	bool WriteWaitingLines();
	bool IsIdle();

	LogOutputFn mpOutputFn = nullptr;
	void* mpContext = nullptr;
	size_t mMaxBytes = 0;

	SpinLock mLock;
	String mWaiting;
	uint64 mDroppedLines = 0;
	bool mbWriting = false;
	CountingSemaphore mWake{0};
};

} // namespace CR

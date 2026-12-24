// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/Format.hpp>
#include <Core/Logging/LogWriter.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Time.hpp>

#include <atomic>
#include <thread>

using namespace CR;

namespace {

constexpr uint32 kPlentyMilliseconds = 20000;

/// An output that can be held shut, as a pipe nothing reads is once it is full.
class HeldOutput
{
public:
	static void Write(void* context, StringView text)
	{
		HeldOutput& output = *static_cast<HeldOutput*>(context);
		output.mbWriting.store(true);

		while (output.mbHeld.load())
		{
			ThreadSleep(1);
		}

		UniqueLock lock(output.mLock);
		output.mText.Append(text);
	}

	void Hold()
	{
		mbHeld.store(true);
	}

	void Release()
	{
		mbHeld.store(false);
	}

	void WaitUntilWriting() const
	{
		while (!mbWriting.load())
		{
			ThreadSleep(1);
		}
	}

	String GetText()
	{
		UniqueLock lock(mLock);

		return mText;
	}

private:
	std::atomic<bool> mbHeld = false;
	std::atomic<bool> mbWriting = false;
	SpinLock mLock;
	String mText;
};

void Finish(LogWriter& writer)
{
	writer.Stop();
	writer.Join();
}

} // namespace

TEST_CASE("A log writer writes every line in the order they were added")
{
	HeldOutput output;
	LogWriter writer(&HeldOutput::Write, &output, 1024 * 1024);
	REQUIRE(writer.Start());

	String expected;

	for (int32 index = 0; index < 5000; ++index)
	{
		const String line = Format("line {}\n", index);
		expected.Append(line.View());
		writer.Add(line.View());
	}

	Finish(writer);
	CHECK(output.GetText() == expected);
}

TEST_CASE("A log writer keeps every line of threads that log at once")
{
	constexpr int32 kThreads = 4;
	constexpr int32 kLines = 1000;

	HeldOutput output;
	LogWriter writer(&HeldOutput::Write, &output, 1024 * 1024);
	REQUIRE(writer.Start());

	Array<std::thread> threads;

	for (int32 thread = 0; thread < kThreads; ++thread)
	{
		threads.PushBack(std::thread([&writer] {
			for (int32 index = 0; index < kLines; ++index)
			{
				writer.Add("0123456789\n");
			}
		}));
	}

	for (std::thread& thread : threads)
	{
		thread.join();
	}

	CHECK(writer.Flush(kPlentyMilliseconds));
	CHECK(output.GetText().Size() == static_cast<size_t>(kThreads) * kLines * 11);
	Finish(writer);
}

TEST_CASE("Adding to a log writer never waits for a blocked output, and dropped lines are counted")
{
	HeldOutput output;
	output.Hold();

	LogWriter writer(&HeldOutput::Write, &output, 10);
	REQUIRE(writer.Start());

	writer.Add("first\n");
	output.WaitUntilWriting();

	const uint64 started = NowMonotonicMilliseconds();
	writer.Add("second\n");
	writer.Add("dropped\n");
	writer.Add("x\n");
	writer.Add("kept\n", true);
	CHECK_FALSE(writer.Flush(20));
	CHECK(NowMonotonicMilliseconds() - started < kPlentyMilliseconds);

	output.Release();
	CHECK(writer.Flush(kPlentyMilliseconds));
	writer.Add("after\n");
	Finish(writer);

	CHECK(
		output.GetText() ==
		"first\nsecond\nkept\n[WRN][Log] 2 log lines were dropped, as nothing read the log fast enough\nafter\n");
}

TEST_CASE("A log writer can be started again after it has stopped")
{
	HeldOutput output;
	LogWriter writer(&HeldOutput::Write, &output, 1024);

	REQUIRE(writer.Start());
	writer.Add("one\n");
	Finish(writer);

	REQUIRE(writer.Start());
	writer.Add("two\n");
	Finish(writer);

	CHECK(output.GetText() == "one\ntwo\n");
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Logging/Logger.hpp>
#include <Shared/LogCapture.hpp>

using namespace CR;

namespace {

LogChannel<> gLogTestChannel{"TestLog", &gLogCore};
LogChannel<> gLogTestChild{"TestChild", &gLogTestChannel};
LogChannel<ELogLevel::Warning> gLogTestCapped{"TestCapped"};

} // namespace

TEST_CASE("A log channel writes formatted messages and respects its level")
{
	ScopedLogCapture capture({&gLogTestChannel});

	gLogTestChannel.SetLevel(ELogLevel::Info);
	gLogTestChannel.Info("count {}", 42);
	gLogTestChannel.Warning("warn");
	gLogTestChannel.Debug("hidden");

	const Array<CapturedLogRecord> records = capture.GetRecords();
	REQUIRE(records.Size() == 2);
	CHECK(records[0].Level == ELogLevel::Info);
	CHECK(records[0].pChannel == &gLogTestChannel);
	CHECK(records[0].Message == "count 42");
	CHECK(records[1].Level == ELogLevel::Warning);
	CHECK(records[1].Message == "warn");

	gLogTestChannel.SetLevel(ELogLevel::Debug);
	gLogTestChannel.Debug("visible");
	CHECK(capture.GetRecords().Size() == 3);
	gLogTestChannel.SetLevel(kDefaultLogLevel);
}

TEST_CASE("A redirect on a parent channel captures child channel messages")
{
	ScopedLogCapture capture({&gLogTestChannel});

	gLogTestChild.Info("from child");

	const Array<CapturedLogRecord> records = capture.GetRecords();
	REQUIRE(records.Size() == 1);
	CHECK(records[0].pChannel == &gLogTestChild);
	CHECK(records[0].Message == "from child");
}

TEST_CASE("A compile-time level ceiling drops messages above it")
{
	ScopedLogCapture capture({&gLogTestCapped});

	gLogTestCapped.SetLevel(ELogLevel::Debug);
	gLogTestCapped.Warning("kept");
	gLogTestCapped.Info("dropped");

	const Array<CapturedLogRecord> records = capture.GetRecords();
	REQUIRE(records.Size() == 1);
	CHECK(records[0].Message == "kept");
}

TEST_CASE("AppendLogLine formats the level, channel and message")
{
	LogRecord record;
	record.Level = ELogLevel::Warning;
	record.pChannel = &gLogTestChannel;
	record.Message = "hello";

	String line;
	AppendLogLine(record, line);
	CHECK(line == "[WRN][TestLog] hello");
}

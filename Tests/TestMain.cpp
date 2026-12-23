// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Shared/Environment.hpp>
#include <Shared/ReportSkipped.hpp>

#include <cstdio>
#include <cstdlib>

namespace {

bool ReportsSkipsByExitCode()
{
	return CR::GetEnvironmentValue("CR_TEST_SKIP_EXIT_CODE") == "1";
}

struct RequireStopsTestListener : doctest::IReporter
{
	explicit RequireStopsTestListener(const doctest::ContextOptions&) {}

	void report_query(const doctest::QueryData&) override {}

	void test_run_start() override {}

	void test_run_end(const doctest::TestRunStats&) override {}

	void test_case_start(const doctest::TestCaseData&) override {}

	void test_case_reenter(const doctest::TestCaseData&) override {}

	void test_case_end(const doctest::CurrentTestCaseStats&) override {}

	void test_case_exception(const doctest::TestCaseException&) override {}

	void subcase_start(const doctest::SubcaseSignature&) override {}

	void subcase_end() override {}

	void log_message(const doctest::MessageData&) override {}

	void test_case_skipped(const doctest::TestCaseData&) override {}

	void log_assert(const doctest::AssertData& data) override
	{
		if (!data.m_failed || (data.m_at & doctest::assertType::is_require) == 0)
		{
			return;
		}

		const CR::String message = CR::Format(
			"{}({}): FATAL ERROR: REQUIRE( {} ) failed with {}, so the test stops here\n",
			data.m_file,
			data.m_line,
			data.m_expr,
			data.m_decomp.c_str());
		std::fputs(message.CStr(), stderr);
		std::fflush(stderr);
		std::fflush(stdout);
		std::_Exit(1);
	}
};

DOCTEST_REGISTER_LISTENER("RequireStopsTest", 0, RequireStopsTestListener);

} // namespace

int main(int argc, char** argv)
{
	doctest::Context context(argc, argv);
	const int result = context.run();

	if (context.shouldExit() || result != 0)
	{
		return result;
	}

	if (CR::gTestSkipped.load(std::memory_order_relaxed) && ReportsSkipsByExitCode())
	{
		return CR::kTestSkippedReturnCode;
	}

	return 0;
}

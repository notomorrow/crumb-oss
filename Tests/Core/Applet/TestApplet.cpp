// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Shared/TestApplet.hpp>

#include <Core/Args/Arg.hpp>

namespace CR {

namespace {

Arg<String> gArgTestAppletGreeting("TestApplet.Greeting", "hello", "What the test applet records");
Arg<int32> gArgTestAppletExitCode("TestApplet.Fail", 0, "Makes the test applet fail when it isn't 0");

} // namespace

String gTestAppletLastGreeting;
int32 gTestAppletRuns = 0;

Result<void> TestApplet::Run()
{
	++gTestAppletRuns;
	gTestAppletLastGreeting = gArgTestAppletGreeting.Get();

	if (gArgTestAppletExitCode.Get() != 0)
	{
		return CR_MAKE_ERROR("asked to fail with {}", gArgTestAppletExitCode.Get());
	}

	return {};
}

CR_DEFINE_APPLET(TestApplet)

} // namespace CR

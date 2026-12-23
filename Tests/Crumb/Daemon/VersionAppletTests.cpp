// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Daemon/VersionApplet.hpp>

using namespace CR;

TEST_CASE("The version command finds the Daemon module's VersionApplet")
{
	CHECK(FindApplet("version") == &GetAppletInfo<Daemon::VersionApplet>());
}

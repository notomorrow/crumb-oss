// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/CrumbVersion.hpp>

using namespace CR;

TEST_CASE("The version line names the program, Crumb's version and the protocol version")
{
	CHECK(FormatVersionLine("crumb") == "crumb 0.1.0 (protocol 1)");
}

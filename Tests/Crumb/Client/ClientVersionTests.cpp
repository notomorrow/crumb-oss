// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Client/ClientVersion.hpp>

using namespace CR;

TEST_CASE("The client describes itself as crumb")
{
	CHECK(DescribeClient().View().StartsWith("crumb "));
}

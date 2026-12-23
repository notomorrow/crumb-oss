// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Server/ServerVersion.hpp>

using namespace CR;

TEST_CASE("The server describes itself as crumbd")
{
	CHECK(DescribeServer().View().StartsWith("crumbd "));
}

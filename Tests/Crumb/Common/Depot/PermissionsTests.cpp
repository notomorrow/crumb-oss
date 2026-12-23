// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/Permissions.hpp>

using namespace CR;

TEST_CASE("Permission levels parse ignoring case and format canonically")
{
	CHECK(*ParsePermissionLevel("none") == EPermissionLevel::None);
	CHECK(*ParsePermissionLevel("Read") == EPermissionLevel::Read);
	CHECK(*ParsePermissionLevel("WRITE") == EPermissionLevel::Write);
	CHECK(*ParsePermissionLevel("Admin") == EPermissionLevel::Admin);
	CHECK_FALSE(ParsePermissionLevel("Super").has_value());
	CHECK_FALSE(ParsePermissionLevel("").has_value());

	CHECK(FormatPermissionLevel(EPermissionLevel::None) == "None");
	CHECK(FormatPermissionLevel(EPermissionLevel::Read) == "Read");
	CHECK(FormatPermissionLevel(EPermissionLevel::Write) == "Write");
	CHECK(FormatPermissionLevel(EPermissionLevel::Admin) == "Admin");
}

TEST_CASE("PermissionsTable applies later matching rows over earlier ones and defaults to None")
{
	PermissionsTable table;
	REQUIRE(table.AddRow("*", false, EPermissionLevel::Read, "//...").has_value());
	REQUIRE(table.AddRow("bob", false, EPermissionLevel::Write, "//Game/Main/...").has_value());
	REQUIRE(table.AddRow("bob", false, EPermissionLevel::None, "//Game/Main/Secret/...").has_value());
	REQUIRE(table.AddRow("admin", false, EPermissionLevel::Admin, "//...").has_value());

	CHECK(table.GetLevel("alice", "//Game/Main/Code.cpp") == EPermissionLevel::Read);
	CHECK(table.GetLevel("BOB", "//Game/Main/Code.cpp") == EPermissionLevel::Write);
	CHECK(table.GetLevel("bob", "//Game/Main/secret/Key.pem") == EPermissionLevel::None);
	CHECK(table.GetLevel("bob", "//Tools/Main/Tool.cpp") == EPermissionLevel::Read);
	CHECK(table.GetLevel("ADMIN", "//Game/Main/Secret/Key.pem") == EPermissionLevel::Admin);

	CHECK(table.IsAdministrator("admin"));
	CHECK(table.IsAdministrator("ADMIN"));
	CHECK_FALSE(table.IsAdministrator("bob"));
	CHECK_FALSE(table.IsAdministrator("alice"));

	// A later row for admin over //... overrides an earlier Admin grant.
	REQUIRE(table.AddRow("admin", false, EPermissionLevel::Read, "//...").has_value());
	CHECK_FALSE(table.IsAdministrator("admin"));

	PermissionsTable empty;
	CHECK(empty.GetLevel("anyone", "//Game/Main/File.txt") == EPermissionLevel::None);
	CHECK_FALSE(empty.IsAdministrator("admin"));
}

TEST_CASE("PermissionsTable refuses invalid subjects, levels and stream-relative patterns")
{
	PermissionsTable table;
	CHECK_FALSE(table.AddRow("", false, EPermissionLevel::Read, "//...").has_value());
	CHECK_FALSE(table.AddRow("*", true, EPermissionLevel::Read, "//...").has_value());
	CHECK_FALSE(table.AddRow("bad/user", false, EPermissionLevel::Read, "//...").has_value());
	CHECK_FALSE(table.AddRow("bob", false, "Owner", "//...").has_value());
	CHECK_FALSE(table.AddRow("bob", false, EPermissionLevel::Read, "Relative/...").has_value());
	CHECK(table.Rows().IsEmpty());
}

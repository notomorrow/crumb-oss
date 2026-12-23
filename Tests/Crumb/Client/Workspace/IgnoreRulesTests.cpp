// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Client/Workspace/IgnoreRules.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

using namespace CR;

TEST_CASE("IgnoreRules: names, anchored paths, negation, comments and .crumb")
{
	Result<IgnoreRules> rules = IgnoreRules::Parse(
		"# Build output\n"
		"\n"
		"*.tmp\n"
		"Intermediate/\n"
		"/Build\n"
		"Content/Raw/...\n"
		"Source/.../*.generated.h\n"
		"!Content/Raw/Keep.psd\n"
		"!Important.tmp\n"
		"  Saved  \r\n",
		".crumbignore");

	REQUIRE(rules.has_value());
	CHECK(rules->Rules().Size() == 8);

	struct Case
	{
		const char* Path;
		bool bIgnored;
	};

	const Case cases[] = {
		{"Notes.tmp", true},
		{"Deep/Folder/Notes.TMP", true},
		{"Important.tmp", false},
		{"Sub/Important.tmp", false},
		{"Notes.tmp.txt", false},
		{"Intermediate/Obj/A.o", true},
		{"Game/Intermediate/A.o", true},
		{"Intermediates/A.o", false},
		{"Build/Out.exe", true},
		{"Build", true},
		{"Game/Build/Out.exe", false},
		{"Content/Raw/Tree.psd", true},
		{"Content/Raw/Keep.psd", false},
		{"content/raw/keep.PSD", false},
		{"Content/Maps/Forest.level", false},
		{"Source/Gen/Main.generated.h", true},
		{"Source/Main.generated.h", false},
		{"Saved/Log.txt", true},
		{".crumb/State.db", true},
		{".CRUMB/Workspace.cdf", true},
		{".crumbignore", false},
		{"Source/Main.cpp", false},
	};

	for (const Case& test : cases)
	{
		CAPTURE(test.Path);
		CHECK(rules->IsIgnored(test.Path) == test.bIgnored);
	}

	Result<IgnoreRules> crumb = IgnoreRules::Parse("!.crumb/...\n!.crumb\n", ".crumbignore");
	REQUIRE(crumb.has_value());
	CHECK(crumb->IsIgnored(".crumb/State.db"));

	Result<IgnoreRules> bad = IgnoreRules::Parse("*.tmp\n\nBad/../Path\n", ".crumbignore");
	REQUIRE_FALSE(bad.has_value());
	CHECK(bad.error().Message().StartsWith(".crumbignore:3:"));

	CHECK_FALSE(IgnoreRules::Parse("!\n", ".crumbignore").has_value());

	const TempPath folder("IgnoreRulesLoad", true);
	Result<IgnoreRules> missing = IgnoreRules::Load(folder.Sub(".crumbignore").View());
	REQUIRE(missing.has_value());
	CHECK(missing->Rules().IsEmpty());
	CHECK_FALSE(missing->IsIgnored("Anything.txt"));

	REQUIRE(WriteTestFile(folder.Sub(".crumbignore").View(), "*.log\n"));
	Result<IgnoreRules> loaded = IgnoreRules::Load(folder.Sub(".crumbignore").View());
	REQUIRE(loaded.has_value());
	CHECK(loaded->IsIgnored("A/b.log"));
}

TEST_CASE("IgnoreRules: a folder is ignored whole only when nothing under it can be brought back")
{
	Result<IgnoreRules> rules = IgnoreRules::Parse(
		"/build/\n"
		"Intermediate\n"
		"/External/vcpkg/\n"
		"Content/Raw/...\n"
		"/Logs\n"
		"!Logs/Keep/Last.txt\n",
		".crumbignore");
	REQUIRE(rules.has_value());

	CHECK(rules->IgnoresFolderFolded("build"));
	CHECK(rules->IgnoresFolderFolded("build/windows"));
	CHECK(rules->IgnoresFolderFolded("game/intermediate"));
	CHECK(rules->IgnoresFolderFolded("external/vcpkg"));
	CHECK(rules->IgnoresFolderFolded("content/raw/trees"));
	CHECK(rules->IgnoresFolderFolded("logs/old"));
	CHECK(rules->IgnoresFolderFolded("logs/keep/other"));
	CHECK(rules->IgnoresFolderFolded(".crumb"));

	CHECK_FALSE(rules->IgnoresFolderFolded("source"));
	CHECK_FALSE(rules->IgnoresFolderFolded("source/build"));
	CHECK_FALSE(rules->IgnoresFolderFolded("external"));
	CHECK_FALSE(rules->IgnoresFolderFolded("content/raw"));
	CHECK_FALSE(rules->IgnoresFolderFolded("logs"));
	CHECK_FALSE(rules->IgnoresFolderFolded("logs/keep"));

	Result<IgnoreRules> any_name = IgnoreRules::Parse("/build\n!Keep.txt\n", ".crumbignore");
	REQUIRE(any_name.has_value());
	CHECK_FALSE(any_name->IgnoresFolderFolded("build"));
	CHECK_FALSE(any_name->IsIgnored("build/Keep.txt"));

	Result<IgnoreRules> wildcard = IgnoreRules::Parse("/build\n!build/.../*.md\n", ".crumbignore");
	REQUIRE(wildcard.has_value());
	CHECK_FALSE(wildcard->IgnoresFolderFolded("build"));

	Result<IgnoreRules> earlier = IgnoreRules::Parse("!Keep.txt\n/build\n", ".crumbignore");
	REQUIRE(earlier.has_value());
	CHECK(earlier->IgnoresFolderFolded("build"));
	CHECK(earlier->IsIgnored("build/Keep.txt"));
}

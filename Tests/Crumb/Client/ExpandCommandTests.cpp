// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Client/ExpandCommand.hpp>
#include <Crumb/Client/ResolveFiles.hpp>

using namespace CR;

TEST_CASE("Commands split into words, with quotes keeping spaces and placeholders filled in whole")
{
	const CommandPlaceholder placeholders[] = {{"{Version}", "1.4 beta"}, {"{Stack}", "beans"}};
	const Result<Array<String>> words =
		ExpandCommand("  pack  \"My Folder/x\"\t--name={Stack}-{Version} {Version} {Other} \"\" ", placeholders);

	REQUIRE(words.has_value());
	REQUIRE(words->Size() == 6);
	CHECK((*words)[0] == "pack");
	CHECK((*words)[1] == "My Folder/x");
	CHECK((*words)[2] == "--name=beans-1.4 beta");
	CHECK((*words)[3] == "1.4 beta");
	CHECK((*words)[4] == "{Other}");
	CHECK((*words)[5] == "");

	CHECK_FALSE(ExpandCommand("pack \"My Folder", placeholders).has_value());
	CHECK_FALSE(ExpandCommand(" \t ", placeholders).has_value());
}

TEST_CASE("A merge tool's command gets the four files, each as one word")
{
	const Result<Array<String>> words =
		ExpandMergeToolCommand("\"C:/Program Files/Merge/merge.exe\" {Base} {Theirs} {Yours} -o {Out}", "b", "t", "C:/My Work/y.txt", "o");

	REQUIRE(words.has_value());
	REQUIRE(words->Size() == 6);
	CHECK((*words)[0] == "C:/Program Files/Merge/merge.exe");
	CHECK((*words)[1] == "b");
	CHECK((*words)[2] == "t");
	CHECK((*words)[3] == "C:/My Work/y.txt");
	CHECK((*words)[4] == "-o");
	CHECK((*words)[5] == "o");

	const Result<Array<String>> unclosed = ExpandMergeToolCommand("merge \"{Base}", "b", "t", "y", "o");
	REQUIRE_FALSE(unclosed.has_value());
	CHECK(unclosed.error().Message().Contains("merge tool"));
	CHECK(unclosed.error().Message().Contains("unclosed quote"));
}

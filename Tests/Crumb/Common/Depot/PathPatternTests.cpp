// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>
#include <Crumb/Common/Depot/WorkspaceView.hpp>

using namespace CR;

namespace {

struct MatchCase
{
	StringView Pattern;
	StringView Path;
	bool bMatches;
};

} // namespace

TEST_CASE("Path patterns match with ... across folders and * within one segment, ignoring case")
{
	const MatchCase cases[] = {
		{"...", "File", true},
		{"...", "A/B/C.txt", true},
		{"Content/Maps/...", "Content/Maps/Forest.level", true},
		{"Content/Maps/...", "Content/Maps/Sub/Deep/Forest.level", true},
		{"Content/Maps/...", "Content/MapsOld/Forest.level", false},
		{"Content/Maps/...", "Content/Maps", false},
		{"Content/Maps/...", "Other/Content/Maps/x", false},
		{"content/maps/...", "Content/MAPS/Forest.level", true},
		{"*.cpp", "Main.cpp", true},
		{"*.cpp", "Source/Main.cpp", false},
		{"*.cpp", "Main.cpp.bak", false},
		{"*.CPP", "main.cpp", true},
		{"Source/*.cpp", "Source/Main.cpp", true},
		{"Source/*.cpp", "Source/Sub/Main.cpp", false},
		{"Source/*", "Source/Main.cpp", true},
		{"Source/*", "Source/Sub/Main.cpp", false},
		{"Source/.../*.cpp", "Source/Sub/Main.cpp", true},
		{"Source/.../*.cpp", "Source/Main.cpp", false},
		{"Source/...cpp", "Source/Main.cpp", true},
		{"Source/...cpp", "Source/A/B/Main.cpp", true},
		{".../*.cpp", "A/B/Main.cpp", true},
		{"M*n.cpp", "Main.cpp", true},
		{"M*n.cpp", "Mn.cpp", true},
		{"M*n.cpp", "Ma/in.cpp", false},
		{"*/*", "A/B", true},
		{"*/*", "A", false},
		{"*/*", "A/B/C", false},
		{"A*B*C", "AxxBxxC", true},
		{"A*B*C", "AxxCxxB", false},
		{"Exact.txt", "Exact.txt", true},
		{"Exact.txt", "exact.TXT", true},
		{"Exact.txt", "Exact.txt2", false},
		{"Caf\xC3\x89/...", "caf\xC3\xA9/menu.txt", true},
		{"\xD0\x96*", "\xD0\xB6\xD1\x83\xD0\xBA", true},
		{"//.../*.level", "//Game/Main/Content/Forest.level", true},
		{"//.../*.level", "//Game/Main/Forest.LEVEL", true},
		{"//.../*.level", "//Game/Main/Forest.level.bak", false},
		{"//Game/.../Intermediate/Bake/...", "//Game/Main/Art/Intermediate/Bake/a.bin", true},
		{"//Game/.../Intermediate/Bake/...", "//Game/Main/Intermediate/Bake/x/y.bin", true},
		{"//Game/.../Intermediate/Bake/...", "//Other/Main/Intermediate/Bake/a.bin", false},
		{"//Game/.../Intermediate/Bake/...", "//Game/Main/Intermediate/Baked/a.bin", false},
		{"//Game/Main/...", "//game/main/x", true},
		{"//Game/Main/...", "//Game/Dev/x", false},
	};

	for (const MatchCase& entry : cases)
	{
		INFO(doctest::String(entry.Pattern.Data(), static_cast<unsigned>(entry.Pattern.Size())));
		INFO(doctest::String(entry.Path.Data(), static_cast<unsigned>(entry.Path.Size())));
		Result<PathPattern> pattern = PathPattern::Parse(entry.Pattern);
		REQUIRE(pattern.has_value());
		CHECK(pattern->Matches(entry.Path) == entry.bMatches);
	}
}

TEST_CASE("A depot pattern matches a whole depot path and a stream pattern the part below the stream")
{
	Result<DepotPath> path = DepotPath::Parse("//Game/Main/Content/Maps/Forest.level");
	Result<PathPattern> depot_pattern = PathPattern::Parse("//.../*.level");
	Result<PathPattern> stream_pattern = PathPattern::Parse("Content/...");
	Result<PathPattern> wrong_stream_pattern = PathPattern::Parse("Main/Content/...");
	REQUIRE(path.has_value());
	REQUIRE(depot_pattern.has_value());
	REQUIRE(stream_pattern.has_value());
	REQUIRE(wrong_stream_pattern.has_value());

	CHECK(depot_pattern->IsDepotPattern());
	CHECK_FALSE(stream_pattern->IsDepotPattern());
	CHECK(depot_pattern->Matches(*path));
	CHECK(stream_pattern->Matches(*path));
	CHECK_FALSE(wrong_stream_pattern->Matches(*path));
	CHECK(stream_pattern->View() == "Content/...");
}

TEST_CASE("A path pattern refuses what a path refuses, apart from its wildcards")
{
	const char* const refused[] = {
		"",
		"/Content",
		"Content/",
		"Content//Maps",
		"./x",
		"../x",
		"Content/../x",
		"a?b",
		"a@b",
		"a#b",
		"a:b",
		"a\\b",
		"x.",
		"*.",
		"CON",
		"//",
		"///x",
	};

	for (const char* text : refused)
	{
		INFO(doctest::String(text));
		Result<PathPattern> pattern = PathPattern::Parse(text);
		REQUIRE_FALSE(pattern.has_value());
		CHECK_FALSE(pattern.error().Message().IsEmpty());
	}

	CHECK(PathPattern::Parse("*").has_value());
	CHECK(PathPattern::Parse("**").has_value());
	CHECK(PathPattern::Parse("//...").has_value());
}

TEST_CASE("A workspace view includes by its last matching line and leaves out what no line names")
{
	const StringView lines[] = {"...", "-Content/Cinematics/...", "Content/Cinematics/Shared/..."};
	Result<WorkspaceView> view = WorkspaceView::Parse(Span<const StringView>(lines, 3));
	REQUIRE(view.has_value());
	REQUIRE(view->Lines().Size() == 3);
	CHECK(view->FormatLine(1) == "-Content/Cinematics/...");

	const MatchCase cases[] = {
		{"", "Source/Main.cpp", true},
		{"", "Content/Maps/Forest.level", true},
		{"", "Content/Cinematics/Intro.mov", false},
		{"", "content/CINEMATICS/Intro.mov", false},
		{"", "Content/Cinematics/Shared/Logo.png", true},
		{"", "Content/CinematicsOld/Intro.mov", true},
	};

	for (const MatchCase& entry : cases)
	{
		INFO(doctest::String(entry.Path.Data(), static_cast<unsigned>(entry.Path.Size())));
		CHECK(view->Includes(entry.Path) == entry.bMatches);
	}

	Result<DepotPath> path = DepotPath::Parse("//Game/Main/Content/Cinematics/Intro.mov");
	REQUIRE(path.has_value());
	CHECK_FALSE(view->Includes(*path));

	WorkspaceView programmer;
	REQUIRE(programmer.AddLine("Source/...").has_value());
	REQUIRE(programmer.AddLine("*.uproject").has_value());
	CHECK(programmer.Includes("Source/Main.cpp"));
	CHECK(programmer.Includes("Game.uproject"));
	CHECK_FALSE(programmer.Includes("Content/Forest.level"));

	WorkspaceView empty;
	CHECK_FALSE(empty.Includes("Anything"));

	WorkspaceView later_include;
	REQUIRE(later_include.AddLine("-Raw/...").has_value());
	REQUIRE(later_include.AddLine("...").has_value());
	CHECK(later_include.Includes("Raw/Art.psd"));
}

TEST_CASE("A workspace view refuses depot paths and bad patterns with the line in the message")
{
	WorkspaceView view;
	Result<> depot = view.AddLine("//Game/Main/...");
	REQUIRE_FALSE(depot.has_value());
	CHECK(depot.error().Message().Contains("//Game/Main/..."));

	Result<> bad = view.AddLine("-Content/../x");
	REQUIRE_FALSE(bad.has_value());
	CHECK(bad.error().Message().Contains("-Content/../x"));

	const StringView lines[] = {"...", "-a?b"};
	CHECK_FALSE(WorkspaceView::Parse(Span<const StringView>(lines, 2)).has_value());
	CHECK(view.Lines().IsEmpty());
}

TEST_CASE("A path pattern matches a path longer than its inline rows hold")
{
	String path("Content");

	while (path.Size() < 1500)
	{
		path.Append("/Folder");
	}

	String level(path.View());
	level.Append("/Forest.level");

	Result<PathPattern> pattern = PathPattern::Parse("Content/.../*.level");
	REQUIRE(pattern.has_value());
	CHECK(pattern->Matches(level.View()));
	CHECK_FALSE(pattern->Matches(path.View()));
}

TEST_CASE("PathPattern identifies exact patterns and matches single-wildcard and prefix-suffix edge cases")
{
	const Result<PathPattern> exact = PathPattern::Parse("Content/Maps/Forest.level");
	REQUIRE(exact.has_value());
	CHECK(exact->IsExact());
	CHECK(exact->FoldedExactPath() == "content/maps/forest.level");
	CHECK(exact->MatchesFolded("content/maps/forest.level"));
	CHECK_FALSE(exact->MatchesFolded("content/maps/forest.level2"));
	CHECK_FALSE(exact->MatchesFolded("content/maps/forest.leve"));

	const Result<PathPattern> wildcard_star = PathPattern::Parse("Content/*.level");
	REQUIRE(wildcard_star.has_value());
	CHECK_FALSE(wildcard_star->IsExact());
	CHECK(wildcard_star->MatchesFolded("content/.level"));
	CHECK(wildcard_star->MatchesFolded("content/a.level"));
	CHECK_FALSE(wildcard_star->MatchesFolded("content/sub/a.level"));
	CHECK_FALSE(wildcard_star->MatchesFolded("content.level"));

	const Result<PathPattern> wildcard_ellipsis = PathPattern::Parse("Content/...level");
	REQUIRE(wildcard_ellipsis.has_value());
	CHECK_FALSE(wildcard_ellipsis->IsExact());
	CHECK(wildcard_ellipsis->MatchesFolded("content/level"));
	CHECK(wildcard_ellipsis->MatchesFolded("content/a/b/forest.level"));
	CHECK_FALSE(wildcard_ellipsis->MatchesFolded("content/leve"));

	const Result<PathPattern> overlapping = PathPattern::Parse("ab*bc");
	REQUIRE(overlapping.has_value());
	CHECK_FALSE(overlapping->MatchesFolded("abc"));
	CHECK(overlapping->MatchesFolded("abbc"));
	CHECK(overlapping->MatchesFolded("abxxbc"));
	CHECK_FALSE(overlapping->MatchesFolded("ab/bc"));

	const Result<PathPattern> multi = PathPattern::Parse("ab*cd*ef");
	REQUIRE(multi.has_value());
	CHECK(multi->MatchesFolded("abcdef"));
	CHECK(multi->MatchesFolded("abxcdyef"));
	CHECK_FALSE(multi->MatchesFolded("abx/cdyef"));
	CHECK_FALSE(multi->MatchesFolded("abxcd/yef"));
	CHECK_FALSE(multi->MatchesFolded("abcde"));

	const StringView lines[] = {"...", "-Content/Private/..."};
	const Result<WorkspaceView> view = WorkspaceView::Parse(Span<const StringView>(lines, 2));
	REQUIRE(view.has_value());
	CHECK(view->IncludesFolded("content/maps/forest.level"));
	CHECK_FALSE(view->IncludesFolded("content/private/secret.txt"));
}

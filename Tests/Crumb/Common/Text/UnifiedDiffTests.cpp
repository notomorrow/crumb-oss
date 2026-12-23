// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/UnifiedDiff.hpp>

using namespace CR;

namespace {

String FormatDiff(StringView base, StringView other, size_t context_lines = 3)
{
	const Array<DiffEdit> edits = DiffText(base, other);
	UnifiedDiffSettings settings;
	settings.ContextLines = context_lines;

	return FormatUnifiedDiff(base, other, Span<const DiffEdit>(edits), settings);
}

constexpr StringView kFifteen =
	"one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\neleven\ntwelve\nthirteen\nfourteen\nfifteen\n";
constexpr StringView kFifteenChanged =
	"one\ntwo\nthree\nFOUR\nfive\nsix\nseven\neight\nnine\nten\neleven\ntwelve\nthirteen\nfourteen\nfifteen\nsixteen\n";
constexpr StringView kTen = "a\nb\nc\nd\ne\nf\ng\nh\ni\nj\n";
constexpr StringView kTenChanged = "a\nB\nc\nd\ne\nf\ng\nh\nI\nj\n";

} // namespace

// The expected texts below are what diff -u --label base --label other prints for the same inputs.

TEST_CASE("FormatUnifiedDiff writes nothing for equal texts")
{
	CHECK(FormatDiff("a\nb\n", "a\nb\n") == "");
}

TEST_CASE("FormatUnifiedDiff splits distant changes into hunks with three lines of context")
{
	CHECK(
		FormatDiff(kFifteen, kFifteenChanged) ==
		"--- base\n+++ other\n"
		"@@ -1,7 +1,7 @@\n one\n two\n three\n-four\n+FOUR\n five\n six\n seven\n"
		"@@ -13,3 +13,4 @@\n thirteen\n fourteen\n fifteen\n+sixteen\n");
}

TEST_CASE("FormatUnifiedDiff joins changes whose gap is at most twice the context")
{
	CHECK(
		FormatDiff(kTen, kTenChanged) ==
		"--- base\n+++ other\n"
		"@@ -1,10 +1,10 @@\n a\n-b\n+B\n c\n d\n e\n f\n g\n h\n-i\n+I\n j\n");
}

TEST_CASE("FormatUnifiedDiff honours the context line count, down to none")
{
	CHECK(
		FormatDiff(kFifteen, kFifteenChanged, 1) ==
		"--- base\n+++ other\n"
		"@@ -3,3 +3,3 @@\n three\n-four\n+FOUR\n five\n"
		"@@ -15 +15,2 @@\n fifteen\n+sixteen\n");
	CHECK(
		FormatDiff(kTen, kTenChanged, 0) ==
		"--- base\n+++ other\n@@ -2 +2 @@\n-b\n+B\n@@ -9 +9 @@\n-i\n+I\n");
	CHECK(
		FormatDiff("keep\ndrop1\ndrop2\nkeep2\n", "keep\nkeep2\n", 0) ==
		"--- base\n+++ other\n@@ -2,2 +1,0 @@\n-drop1\n-drop2\n");
}

TEST_CASE("FormatUnifiedDiff marks a last line with no newline")
{
	CHECK(
		FormatDiff("a\nb\nc", "a\nb\nc\n") ==
		"--- base\n+++ other\n@@ -1,3 +1,3 @@\n a\n b\n-c\n\\ No newline at end of file\n+c\n");
	CHECK(
		FormatDiff("x\ny\n", "w\nx\ny\nz") ==
		"--- base\n+++ other\n@@ -1,2 +1,4 @@\n+w\n x\n y\n+z\n\\ No newline at end of file\n");
}

TEST_CASE("FormatUnifiedDiff writes an empty range as the line before it")
{
	CHECK(FormatDiff("", "only\n") == "--- base\n+++ other\n@@ -0,0 +1 @@\n+only\n");
	CHECK(
		FormatDiff("keep\ndrop1\ndrop2\nkeep2\n", "keep\nkeep2\n") ==
		"--- base\n+++ other\n@@ -1,4 +1,2 @@\n keep\n-drop1\n-drop2\n keep2\n");
}

TEST_CASE("FormatUnifiedDiff uses the labels it is given")
{
	const Array<DiffEdit> edits = DiffText("a\n", "b\n");
	UnifiedDiffSettings settings;
	settings.BaseLabel = "//Game/Main/a.txt#3";
	settings.OtherLabel = "a.txt";

	CHECK(
		FormatUnifiedDiff("a\n", "b\n", Span<const DiffEdit>(edits), settings) ==
		"--- //Game/Main/a.txt#3\n+++ a.txt\n@@ -1 +1 @@\n-a\n+b\n");
}

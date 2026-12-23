// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Text/MergeText.hpp>

using namespace CR;

namespace {


String MergeClean(StringView base, StringView yours, StringView theirs, const MergeSettings& settings = {})
{
	const MergeResult result = MergeText(base, yours, theirs, settings);
	CHECK(result.GetConflictCount() == 0);

	return result.Text;
}

} // namespace

TEST_CASE("MergeText takes the side that changed a region")
{
	const StringView base = "a\nb\nc\n";

	CHECK(MergeClean(base, base, base) == base);
	CHECK(MergeClean(base, "a\nB\nc\n", base) == "a\nB\nc\n");
	CHECK(MergeClean(base, base, "a\nb\nc\nd\n") == "a\nb\nc\nd\n");
	CHECK(MergeClean(base, "b\nc\n", base) == "b\nc\n");
	CHECK(MergeClean("", "", "new\n") == "new\n");
	CHECK(MergeClean("", "", "") == "");
}

TEST_CASE("MergeText combines changes to separate regions")
{
	CHECK(
		MergeClean("1\n2\n3\n4\n5\n6\n7\n", "1\nTWO\n3\n4\n5\n6\n7\n", "1\n2\n3\n4\n5\nSIX\n7\n") ==
		"1\nTWO\n3\n4\n5\nSIX\n7\n");
	CHECK(MergeClean("1\n2\n3\n4\n5\n", "0\n1\n2\n3\n4\n5\n", "1\n2\n3\n4\n5\n6\n") == "0\n1\n2\n3\n4\n5\n6\n");
	CHECK(MergeClean("1\n2\n3\n4\n5\n", "1\n3\n4\n5\n", "1\n2\n3\n4\n") == "1\n3\n4\n");
}

TEST_CASE("MergeText merges adjacent changes that share no base line")
{
	CHECK(MergeClean("a\nb\nc\nd\n", "a\nB\nc\nd\n", "a\nb\nC\nd\n") == "a\nB\nC\nd\n");
	CHECK(MergeClean("a\nb\nc\nd\n", "a\nc\nd\n", "a\nb\nC\nd\n") == "a\nC\nd\n");
	CHECK(MergeClean("a\nb\nc\n", "a\nnew\nb\nc\n", "a\nB\nc\n") == "a\nnew\nB\nc\n");
	CHECK(MergeClean("a\nb\nc\n", "a\nB\nc\n", "a\nb\nnew\nc\n") == "a\nB\nnew\nc\n");
}

TEST_CASE("MergeText takes an identical change on both sides once")
{
	CHECK(MergeClean("a\nb\nc\n", "a\nX\nc\n", "a\nX\nc\n") == "a\nX\nc\n");
	CHECK(MergeClean("a\nc\n", "a\nb\nc\n", "a\nb\nc\n") == "a\nb\nc\n");
	CHECK(MergeClean("a\nb\nc\n", "a\nc\n", "a\nc\n") == "a\nc\n");
	CHECK(MergeClean("a\nb\nc\nd\n", "A\nb\nc\nD\n", "A\nb\nc\nd\n") == "A\nb\nc\nD\n");
}

TEST_CASE("MergeText writes a conflict with markers, the base and its ranges")
{
	const MergeResult result = MergeText("a\nb\nc\n", "a\nY\nc\n", "a\nT1\nT2\nc\n");

	CHECK(result.Text == "a\n<<<<<<< yours\nY\n||||||| base\nb\n=======\nT1\nT2\n>>>>>>> theirs\nc\n");
	REQUIRE(result.GetConflictCount() == 1);
	CHECK(result.HasConflicts());
	CHECK(result.Conflicts[0] == MergeConflict{1, 1, 1, 1, 1, 2, 1, 8});
}

TEST_CASE("MergeText appends the caller's labels to the markers")
{
	MergeSettings settings;
	settings.YoursLabel = "p31";
	settings.BaseLabel = "1200";
	settings.TheirsLabel = "1204";

	const MergeResult result = MergeText("x\n", "y\n", "z\n", settings);

	CHECK(result.Text == "<<<<<<< yours p31\ny\n||||||| base 1200\nx\n=======\nz\n>>>>>>> theirs 1204\n");
}

TEST_CASE("MergeText conflicts at the start and at the end of the text")
{
	const MergeResult start = MergeText("a\nb\nc\n", "Y\nb\nc\n", "T\nb\nc\n");

	CHECK(start.Text == "<<<<<<< yours\nY\n||||||| base\na\n=======\nT\n>>>>>>> theirs\nb\nc\n");
	REQUIRE(start.GetConflictCount() == 1);
	CHECK(start.Conflicts[0] == MergeConflict{0, 1, 0, 1, 0, 1, 0, 7});

	const MergeResult end = MergeText("a\nb\nc\n", "a\nb\nY\n", "a\nb\nT\n");

	CHECK(end.Text == "a\nb\n<<<<<<< yours\nY\n||||||| base\nc\n=======\nT\n>>>>>>> theirs\n");
	REQUIRE(end.GetConflictCount() == 1);
	CHECK(end.Conflicts[0] == MergeConflict{2, 1, 2, 1, 2, 1, 2, 7});
}

TEST_CASE("MergeText conflicts when one side deletes lines the other edits")
{
	const MergeResult result = MergeText("a\nb\nc\nd\n", "a\nd\n", "a\nb\nC\nd\n");

	CHECK(result.Text == "a\n<<<<<<< yours\n||||||| base\nb\nc\n=======\nb\nC\n>>>>>>> theirs\nd\n");
	REQUIRE(result.GetConflictCount() == 1);
	CHECK(result.Conflicts[0] == MergeConflict{1, 2, 1, 0, 1, 2, 1, 8});
}

TEST_CASE("MergeText conflicts when both sides add different lines at the same place")
{
	const MergeResult result = MergeText("a\nb\n", "a\nY\nb\n", "a\nT\nb\n");

	CHECK(result.Text == "a\n<<<<<<< yours\nY\n||||||| base\n=======\nT\n>>>>>>> theirs\nb\n");
	REQUIRE(result.GetConflictCount() == 1);
	CHECK(result.Conflicts[0] == MergeConflict{1, 0, 1, 1, 1, 1, 1, 6});

	const MergeResult at_end = MergeText("a\n", "a\nY\n", "a\nT\n");
	CHECK(at_end.GetConflictCount() == 1);

	CHECK(MergeClean("a\nb\n", "a\nX\nb\n", "a\nX\nb\n") == "a\nX\nb\n");
}

TEST_CASE("MergeText joins overlapping changes into one conflict")
{
	const MergeResult result = MergeText("1\n2\n3\n4\n5\n", "1\nA\nB\n4\n5\n", "1\n2\nC\nD\n5\n");

	CHECK(result.Text == "1\n<<<<<<< yours\nA\nB\n4\n||||||| base\n2\n3\n4\n=======\n2\nC\nD\n>>>>>>> theirs\n5\n");
	REQUIRE(result.GetConflictCount() == 1);
	CHECK(result.Conflicts[0] == MergeConflict{1, 3, 1, 3, 1, 3, 1, 13});
}

TEST_CASE("MergeText counts each separate conflict")
{
	const MergeResult result = MergeText("a\nb\nc\nd\ne\n", "Y\nb\nc\nd\nY\n", "T\nb\nC\nd\nT\n");

	CHECK(result.GetConflictCount() == 2);
	CHECK(
		result.Text ==
		"<<<<<<< yours\nY\n||||||| base\na\n=======\nT\n>>>>>>> theirs\nb\nC\nd\n"
		"<<<<<<< yours\nY\n||||||| base\ne\n=======\nT\n>>>>>>> theirs\n");
	CHECK(result.Conflicts[1].MergedStart == 10);
}

TEST_CASE("MergeText compares CR LF and LF lines as equal and writes the line ending it is asked for")
{
	const StringView base = "a\nb\nc\nd\n";
	const StringView yours = "a\r\nB\r\nc\r\nd\r\n";
	const StringView theirs = "a\nb\nc\nD\n";

	CHECK(MergeClean(base, yours, theirs) == "a\nB\nc\nD\n");

	MergeSettings settings;
	settings.LineEndings = ELineEndings::CRLF;
	CHECK(MergeClean(base, yours, theirs, settings) == "a\r\nB\r\nc\r\nD\r\n");

	const MergeResult conflict = MergeText("a\r\nb\r\n", "a\r\nY\r\n", "a\r\nT\r\n", settings);
	CHECK(conflict.Text == "a\r\n<<<<<<< yours\r\nY\r\n||||||| base\r\nb\r\n=======\r\nT\r\n>>>>>>> theirs\r\n");
}

TEST_CASE("MergeText keeps a missing final newline from the side whose last line it took")
{
	CHECK(MergeClean("a\nb", "A\nb", "a\nb") == "A\nb");
	CHECK(MergeClean("a\nb\n", "a\nb\n", "a\nb") == "a\nb");
	CHECK(MergeClean("a\nb", "a\nb\n", "a\nb") == "a\nb\n");
	CHECK(MergeClean("a\nb\nc", "A\nb\nc", "a\nb\nC") == "A\nb\nC");
}

TEST_CASE("MergeText gives a line without a newline one when something follows it")
{
	CHECK(MergeClean("a\nb\n", "a\nb", "a\nb\nc\n") == "a\nb\nc\n");

	const MergeResult conflict = MergeText("a\nb\n", "a\nY", "a\nT");

	CHECK(conflict.Text == "a\n<<<<<<< yours\nY\n||||||| base\nb\n=======\nT\n>>>>>>> theirs\n");
}

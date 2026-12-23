// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Text/DiffText.hpp>
#include <Crumb/Common/Text/TextTestSupport.hpp>

#include <Core/Format.hpp>

#include <algorithm>

using namespace CR;
using namespace CR::TextTest;

namespace {






struct DiffCase
{
	const char* Name;
	StringView Base;
	StringView Other;
	size_t EditCount;
	size_t ChangedLines;
};

size_t CountChangedLines(const Array<DiffEdit>& edits)
{
	size_t count = 0;

	for (const DiffEdit& edit : edits)
	{
		count += edit.BaseCount + edit.OtherCount;
	}

	return count;
}


size_t CountMinimalChangedLines(const Array<uint32>& base, const Array<uint32>& other)
{
	Array<size_t> row(other.Size() + 1, 0);
	Array<size_t> previous(other.Size() + 1, 0);

	for (size_t i = 1; i <= base.Size(); ++i)
	{
		for (size_t j = 1; j <= other.Size(); ++j)
		{
			row[j] = base[i - 1] == other[j - 1] ? previous[j - 1] + 1 : std::max(previous[j], row[j - 1]);
		}

		std::swap(row, previous);
	}

	return base.Size() + other.Size() - 2 * previous[other.Size()];
}


String MakeRandomText(Random& random, size_t count, size_t alphabet, bool final_newline)
{
	Array<String> lines;

	for (size_t index = 0; index < count; ++index)
	{
		lines.PushBack(Format("l{}", random.Below(alphabet)));
	}

	return JoinLines(lines, final_newline);
}

} // namespace

TEST_CASE("DiffText turns base into other for each case in the table")
{
	const DiffCase cases[] = {
		{"both empty", "", "", 0, 0},
		{"identical", "a\nb\nc\n", "a\nb\nc\n", 0, 0},
		{"insert into empty", "", "a\nb\n", 1, 2},
		{"delete everything", "a\nb\n", "", 1, 2},
		{"pure insert", "a\nc\n", "a\nb\nc\n", 1, 1},
		{"pure insert at start", "b\nc\n", "a\nb\nc\n", 1, 1},
		{"pure insert at end", "a\nb\n", "a\nb\nc\n", 1, 1},
		{"pure delete", "a\nb\nc\n", "a\nc\n", 1, 1},
		{"replace", "a\nb\nc\n", "a\nB\nc\n", 1, 2},
		{"replace everything", "a\nb\n", "x\ny\nz\n", 1, 5},
		{"two separate changes", "a\nb\nc\nd\ne\n", "a\nB\nc\nD\ne\n", 2, 4},
		{"moved block", "a\nb\nc\nd\ne\nf\n", "d\ne\nf\na\nb\nc\n", 2, 6},
		{"repeated lines removed", "x\nx\nx\nx\n", "x\nx\n", 1, 2},
		{"repeated lines added", "x\n", "x\nx\nx\n", 1, 2},
		{"alternating repeats", "a\nx\na\nx\n", "x\na\nx\na\n", 2, 2},
		{"base has no trailing newline", "a\nb", "a\nb\n", 1, 2},
		{"other has no trailing newline", "a\nb\n", "a\nb", 1, 2},
		{"neither has a trailing newline", "a\nb", "a\nc", 1, 2},
		{"same last line without newline", "a\nz", "b\nz", 1, 2},
		{"only blank lines", "\n\n\n", "\n\n", 1, 1},
		{"single line without newline to empty", "a", "", 1, 1},
	};

	for (const DiffCase& row : cases)
	{
		CAPTURE(row.Name);

		const Array<DiffEdit> edits = DiffText(row.Base, row.Other);
		bool valid = false;
		const String applied = ApplyEdits(row.Base, row.Other, edits, valid);

		CHECK(valid);
		CHECK(applied == row.Other);
		CHECK(edits.Size() == row.EditCount);
		CHECK(CountChangedLines(edits) == row.ChangedLines);
	}
}

TEST_CASE("DiffText reports exact ranges for a pure insert, a pure delete and a replace")
{
	CHECK(DiffText("a\nc\n", "a\nb\nc\n") == Array<DiffEdit>{DiffEdit{1, 0, 1, 1}});
	CHECK(DiffText("a\nb\nc\n", "a\nc\n") == Array<DiffEdit>{DiffEdit{1, 1, 1, 0}});
	CHECK(DiffText("a\nb\nc\n", "a\nB\nc\n") == Array<DiffEdit>{DiffEdit{1, 1, 1, 1}});
	CHECK(DiffText("", "a\n") == Array<DiffEdit>{DiffEdit{0, 0, 0, 1}});
}

TEST_CASE("DiffText slides an insert of a repeated line to its lowest place")
{
	CHECK(DiffText("a\nx\nb\n", "a\nx\nx\nb\n") == Array<DiffEdit>{DiffEdit{2, 0, 2, 1}});
	CHECK(DiffText("a\nx\nx\nb\n", "a\nx\nb\n") == Array<DiffEdit>{DiffEdit{2, 1, 2, 0}});
	CHECK(DiffText("x\nx\n", "x\nx\nx\n") == Array<DiffEdit>{DiffEdit{2, 0, 2, 1}});
}

TEST_CASE("DiffText treats CR LF and LF lines as equal unless told not to")
{
	CHECK(DiffText("a\r\nb\r\n", "a\nb\n").IsEmpty());
	CHECK(DiffText("a\r\nb\r\n", "a\nB\n") == Array<DiffEdit>{DiffEdit{1, 1, 1, 1}});

	DiffSettings exact;
	exact.bIgnoreLineEndingStyle = false;
	CHECK(DiffText("a\r\nb\n", "a\nb\n", exact) == Array<DiffEdit>{DiffEdit{0, 1, 0, 1}});
}

TEST_CASE("DiffText finds a minimal edit list for random small texts")
{
	Random random(0x5EED0001);

	for (int round = 0; round < 400; ++round)
	{
		const String base = MakeRandomText(random, random.Below(30), 1 + random.Below(6), random.Below(4) != 0);
		const String other = MakeRandomText(random, random.Below(30), 1 + random.Below(6), random.Below(4) != 0);
		CAPTURE(base);
		CAPTURE(other);

		const Array<DiffEdit> edits = DiffText(base, other);
		bool valid = false;

		CHECK(ApplyEdits(base, other, edits, valid) == other);
		CHECK(valid);

		LineInterner interner;
		const TextLines base_lines(base, interner, true);
		const TextLines other_lines(other, interner, true);
		Array<uint32> base_ids(base_lines.GetIds().Data(), base_lines.GetCount());
		Array<uint32> other_ids(other_lines.GetIds().Data(), other_lines.GetCount());

		CHECK(CountChangedLines(edits) == CountMinimalChangedLines(base_ids, other_ids));
	}
}

TEST_CASE("DiffText stays correct and bounded when the cost limit cuts the search short")
{
	Random random(0x5EED0002);
	const String base = MakeRandomText(random, 20000, 2, true);
	const String other = MakeRandomText(random, 20000, 2, true);

	DiffSettings settings;
	settings.MaxCost = 32;

	for (const DiffSettings& used : {settings, DiffSettings()})
	{
		const Array<DiffEdit> edits = DiffText(base, other, used);
		bool valid = false;

		CHECK(ApplyEdits(base, other, edits, valid) == other);
		CHECK(valid);
	}
}

TEST_CASE("DiffText handles large texts whose lines are mostly unique")
{
	Array<String> base_lines;
	Array<String> other_lines;

	for (size_t index = 0; index < 200000; ++index)
	{
		base_lines.PushBack(Format("line {}", index));

		if (index % 1000 == 0)
		{
			other_lines.PushBack(Format("changed {}", index));
		}
		else if (index % 777 != 0)
		{
			other_lines.PushBack(Format("line {}", index));
		}
	}

	const String base = JoinLines(base_lines, true);
	const String other = JoinLines(other_lines, true);
	const Array<DiffEdit> edits = DiffText(base, other);
	bool valid = false;

	CHECK(ApplyEdits(base, other, edits, valid) == other);
	CHECK(valid);
	CHECK(edits.Size() == 200 + 258 - 1);

	Array<String> reversed;

	for (size_t index = base_lines.Size(); index > 0; --index)
	{
		reversed.PushBack(base_lines[index - 1]);
	}

	const String backwards = JoinLines(reversed, true);
	const Array<DiffEdit> reversed_edits = DiffText(base, backwards);

	CHECK(ApplyEdits(base, backwards, reversed_edits, valid) == backwards);
	CHECK(valid);
}

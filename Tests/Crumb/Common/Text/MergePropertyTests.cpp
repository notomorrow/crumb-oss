// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Text/MergeText.hpp>
#include <Crumb/Common/Text/TextTestSupport.hpp>

#include <Core/Format.hpp>

using namespace CR;
using namespace CR::TextTest;

namespace {


Array<String> MakeLines(Random& random, StringView prefix, size_t count)
{
	Array<String> lines;

	for (size_t index = 0; index < count; ++index)
	{
		lines.PushBack(Format("{}{}", prefix, random.Below(5)));
	}

	return lines;
}


Array<String> EditLines(Random& random, const Array<String>& lines, StringView prefix, uint64& unique)
{
	Array<String> edited = lines;
	const size_t operations = 1 + random.Below(4);

	for (size_t operation = 0; operation < operations; ++operation)
	{
		const size_t kind = random.Below(3);
		const String line =
			random.Below(2) == 0 ? Format("{}{}", prefix, random.Below(5)) : Format("{}new{}", prefix, unique++);

		if (kind == 0 || edited.IsEmpty())
		{
			edited.Insert(random.Below(edited.Size() + 1), line);
		}
		else if (kind == 1)
		{
			edited.EraseAt(random.Below(edited.Size()));
		}
		else
		{
			edited[random.Below(edited.Size())] = line;
		}
	}

	return edited;
}

Array<String> Concatenate(const Array<String>& first, StringView middle, const Array<String>& last)
{
	Array<String> lines = first;
	lines.PushBack(String(middle));

	for (const String& line : last)
	{
		lines.PushBack(line);
	}

	return lines;
}

} // namespace

TEST_CASE("MergeText with an unchanged side or equal sides gives the changed text")
{
	Random random(0x5EED0003);
	uint64 unique = 0;

	for (int round = 0; round < 500; ++round)
	{
		const Array<String> base_lines = MakeLines(random, "l", random.Below(25));
		const String base = JoinLines(base_lines, random.Below(5) != 0);
		const String changed = JoinLines(EditLines(random, base_lines, "l", unique), random.Below(5) != 0);
		CAPTURE(base);
		CAPTURE(changed);

		const MergeResult yours_only = MergeText(base, changed, base);
		const MergeResult theirs_only = MergeText(base, base, changed);
		const MergeResult both = MergeText(base, changed, changed);

		CHECK(yours_only.Text == changed);
		CHECK_FALSE(yours_only.HasConflicts());
		CHECK(theirs_only.Text == changed);
		CHECK_FALSE(theirs_only.HasConflicts());
		CHECK(both.Text == changed);
		CHECK_FALSE(both.HasConflicts());
	}
}

TEST_CASE("MergeText merges random edits to separate regions without conflict")
{
	Random random(0x5EED0004);
	uint64 unique = 0;

	for (int round = 0; round < 500; ++round)
	{
		const Array<String> first = MakeLines(random, "a", random.Below(15));
		const Array<String> last = MakeLines(random, "b", random.Below(15));
		const String base = JoinLines(Concatenate(first, "split", last), true);
		const Array<String> yours_first = EditLines(random, first, "a", unique);
		const Array<String> theirs_last = EditLines(random, last, "b", unique);
		const bool theirs_final_newline = random.Below(4) != 0;
		const String yours = JoinLines(Concatenate(yours_first, "split", last), true);
		const String theirs = JoinLines(Concatenate(first, "split", theirs_last), theirs_final_newline);
		const String expected = JoinLines(Concatenate(yours_first, "split", theirs_last), theirs_final_newline);
		CAPTURE(base);
		CAPTURE(yours);
		CAPTURE(theirs);

		const MergeResult result = MergeText(base, yours, theirs);

		CHECK_FALSE(result.HasConflicts());
		CHECK(result.Text == expected);
	}
}

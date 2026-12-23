// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Algorithms.hpp>
#include <Core/Containers/Array.hpp>

namespace {

using namespace CR;

struct Keyed
{
	int Key = 0;
	int Order = 0;
};

} // namespace

TEST_CASE("Sort orders an array, with or without a comparison")
{
	Array<int> array = {5, 3, 9, 1, 7, 3};

	Sort(array);
	CHECK(array == Array<int>{1, 3, 3, 5, 7, 9});

	Sort(array, [](int left, int right) { return left > right; });
	CHECK(array == Array<int>{9, 7, 5, 3, 3, 1});

	Array<int> empty;
	Sort(empty);
	CHECK(empty.IsEmpty());
}

TEST_CASE("StableSort keeps equal elements in their order")
{
	Array<Keyed> array = {{2, 0}, {1, 1}, {2, 2}, {1, 3}, {2, 4}};

	StableSort(array, [](const Keyed& left, const Keyed& right) { return left.Key < right.Key; });

	const int expected_order[] = {1, 3, 0, 2, 4};

	for (size_t index = 0; index < array.Size(); ++index)
	{
		CHECK(array[index].Order == expected_order[index]);
	}
}

TEST_CASE("Binary searches find positions in a sorted array")
{
	const Array<int> array = {1, 3, 3, 5, 7, 9};

	CHECK(LowerBound(array, 3) == 1);
	CHECK(UpperBound(array, 3) == 3);
	CHECK(LowerBound(array, 0) == 0);
	CHECK(LowerBound(array, 10) == array.Size());

	CHECK(BinarySearch(array, 7) == 4);
	CHECK(BinarySearch(array, 4) == kInvalidIndex);
	CHECK(BinarySearch(array, 10) == kInvalidIndex);
}

TEST_CASE("FindIndexIf and Reverse work on any contiguous range")
{
	Array<int> array = {1, 3, 5, 7, 9};

	CHECK(FindIndexIf(array, [](int value) { return value > 5; }) == 3);
	CHECK(FindIndexIf(array, [](int value) { return value > 100; }) == kInvalidIndex);

	Reverse(array);
	CHECK(array == Array<int>{9, 7, 5, 3, 1});
}

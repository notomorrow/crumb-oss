// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Algorithms.hpp>
#include <Core/Containers/Array.hpp>

namespace {

using namespace CR;

struct Item
{
	int Id = 0;
	float Weight = 0.0f;
	bool bActive = false;

	bool IsActive() const
	{
		return bActive;
	}

	float GetWeight() const
	{
		return Weight;
	}

	bool operator==(const Item& other) const = default;
};

bool IsHeavy(const Item& item)
{
	return item.Weight > 2.0f;
}

Array<Item> MakeItems()
{
	return {Item{1, 1.0f, true}, Item{2, 2.5f, false}, Item{3, 3.0f, true}, Item{4, 0.5f, false}};
}

} // namespace

TEST_CASE("FindIf takes a member, a member function, a function and a lambda")
{
	const Array<Item> items = MakeItems();

	CHECK(FindIf(items, &Item::bActive)->Id == 1);
	CHECK(FindIf(items, &Item::IsActive)->Id == 1);
	CHECK(FindIf(items, &IsHeavy)->Id == 2);
	CHECK(FindIf(items, IsHeavy)->Id == 2);
	CHECK(FindIf(items, [](const Item& item) { return item.Id == 4; })->Id == 4);
	CHECK(FindIf(items, [](const Item& item) { return item.Id == 9; }) == items.end());
	CHECK(FindIndexIf(items, &Item::IsActive) == 0);
	CHECK(FindIndexIf(items, &IsHeavy) == 1);
}

TEST_CASE("AnyOf and Every take member pointers")
{
	const Array<Item> items = MakeItems();
	const Array<Item> empty;

	CHECK(AnyOf(items, &Item::bActive));
	CHECK_FALSE(Every(items, &Item::IsActive));
	CHECK(Every(items, [](const Item& item) { return item.Id > 0; }));
	CHECK_FALSE(AnyOf(empty, &Item::bActive));
	CHECK(Every(empty, &Item::bActive));
}

TEST_CASE("Sum totals a member or a member function")
{
	const Array<Item> items = MakeItems();

	CHECK(Sum(items, &Item::Id) == 10);
	CHECK(Sum(items, &Item::GetWeight) == doctest::Approx(7.0f));
	CHECK(Sum(Array<Item>(), &Item::Weight) == 0.0f);
}

TEST_CASE("Filter and MapToArray take member pointers")
{
	const Array<Item> items = MakeItems();

	const Array<Item> active = Filter(items, &Item::IsActive);
	REQUIRE(active.Size() == 2);
	CHECK(active[0].Id == 1);
	CHECK(active[1].Id == 3);

	const Array<int> ids = MapToArray(items, &Item::Id);
	CHECK(ids == Array<int>{1, 2, 3, 4});

	const Array<float> weights = MapToArray(items, &Item::GetWeight);
	CHECK(weights == Array<float>{1.0f, 2.5f, 3.0f, 0.5f});
}

TEST_CASE("Array RemoveIf takes member pointers")
{
	Array<Item> items = MakeItems();

	CHECK(items.RemoveIf(&Item::bActive) == 2);
	REQUIRE(items.Size() == 2);
	CHECK(items[0].Id == 2);
	CHECK(items[1].Id == 4);
	CHECK(items.RemoveIf(&IsHeavy) == 1);
	CHECK(items.Size() == 1);
}

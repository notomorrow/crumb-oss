// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashSet.hpp>
#include <Core/Containers/String.hpp>
#include <Shared/DeathTest.hpp>

#include <random>
#include <unordered_set>

namespace {

using namespace CR;

} // namespace

TEST_CASE("Set matches std::unordered_set over random inserts and erases")
{
	HashSet<uint64> set;
	std::unordered_set<uint64> reference;
	std::mt19937_64 random(99);

	for (int step = 0; step < 50000; ++step)
	{
		const uint64 value = random() % 5000;

		if (random() % 3 == 0)
		{
			CHECK(set.Erase(value) == (reference.erase(value) == 1));
		}
		else
		{
			CHECK(set.Insert(value) == reference.insert(value).second);
		}
	}

	CHECK(set.Size() == reference.size());

	for (uint64 value : reference)
	{
		CHECK(set.Contains(value));
	}

	size_t visited = 0;

	for (const uint64& value : set)
	{
		CHECK(reference.count(value) == 1);
		++visited;
	}

	CHECK(visited == reference.size());
}

TEST_CASE("Set finds elements and compares by contents")
{
	HashSet<int> set = {3, 1, 2, 3};
	CHECK(set.Size() == 3);
	CHECK(*set.Find(2) == 2);
	CHECK(set.Find(4) == set.end());

	HashSet<int> other = {1, 2, 3};
	CHECK(set == other);

	other.Insert(4);
	CHECK_FALSE(set == other);

	CHECK(other.RemoveIf([](int value) { return value > 2; }) == 2);
	CHECK(other == HashSet<int>{1, 2});
}

TEST_CASE("Set elements keep their addresses while others come and go")
{
	HashSet<int, DynamicAllocator, EHashTablePolicy::NotPooled> set;
	set.Insert(-1);
	const int* element = &*set.Find(-1);

	for (int value = 0; value < 4000; ++value)
	{
		set.Insert(value);
	}

	for (int value = 0; value < 4000; value += 2)
	{
		set.Erase(value);
	}

	CHECK(&*set.Find(-1) == element);
}

TEST_CASE("HashSet Find returns an iterator, end when absent, and erases through it")
{
	HashSet<String> set = {"x", "y", "z"};

	const auto found = set.Find("y");
	REQUIRE(found != set.end());
	CHECK(*found == "y");
	CHECK(set.Find("w") == set.end());
	CHECK(*set.FindAs(StringView("z")) == "z");
	CHECK(set.FindAs(StringView("w")) == set.end());

	set.Erase(set.Find("y"));
	CHECK(set.Size() == 2);
	CHECK(set.Find("y") == set.end());
}

TEST_CASE("HashSet Erase returns the next iterator so a walk can erase as it goes")
{
	HashSet<int> set;

	for (int value = 0; value < 500; ++value)
	{
		set.Insert(value);
	}

	size_t visited = 0;

	for (HashSet<int>::ConstIterator it = set.begin(); it != set.end();)
	{
		++visited;

		if (*it % 2 == 0)
		{
			it = set.Erase(it);
		}
		else
		{
			++it;
		}
	}

	CHECK(visited == 500);
	CHECK(set.Size() == 250);
	CHECK(set.Erase(set.end()) == set.end());

	for (int value = 0; value < 500; ++value)
	{
		CHECK(set.Contains(value) == (value % 2 != 0));
	}
}

#if CR_ASSERTS
TEST_CASE("HashSet asserts when erasing an iterator from another set")
{
	HashSet<int> set = {1};
	HashSet<int> other = {1};

	CHECK(Asserts("belongs to another hash table", [&] { set.Erase(other.Find(1)); }));
	CHECK_FALSE(Asserts("belongs to another hash table", [&] { set.Erase(set.Find(1)); }));
}
#endif

TEST_CASE("HashSet Find on an empty set returns end")
{
	HashSet<String> set;

	CHECK(set.Find("a") == set.end());
	CHECK(set.Find(String("a")) == set.end());
	CHECK(set.FindAs(StringView("a")) == set.end());
}

TEST_CASE("HashSet walks on from a found iterator through the remaining buckets")
{
	HashSet<int> set;

	for (int value = 0; value < 100; ++value)
	{
		set.Insert(value * 13);
	}

	Array<int> order;

	for (int value : set)
	{
		order.PushBack(value);
	}

	REQUIRE(order.Size() == 100);

	for (size_t start = 0; start < order.Size(); ++start)
	{
		size_t index = start;

		for (auto it = set.Find(order[start]); it != set.end(); ++it)
		{
			REQUIRE(index < order.Size());
			CHECK(*it == order[index++]);
		}

		CHECK(index == order.Size());
	}
}

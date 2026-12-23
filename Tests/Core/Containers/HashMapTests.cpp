// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/String.hpp>
#include <Shared/CountingAllocator.hpp>
#include <Shared/DeathTest.hpp>

#include <random>

#include <unordered_map>

namespace {

using namespace CR;

int gLiveValues = 0;

struct Counted
{
	int Value = 0;

	Counted()
	{
		++gLiveValues;
	}

	Counted(int value) : Value(value)
	{
		++gLiveValues;
	}

	Counted(const Counted& other) : Value(other.Value)
	{
		++gLiveValues;
	}

	Counted& operator=(const Counted& other) = default;

	~Counted()
	{
		--gLiveValues;
	}

	bool operator==(const Counted& other) const = default;
};

struct NamedKey
{
	int Id = 0;

	uint64 GetHash() const
	{
		return static_cast<uint64>(Id) * 31;
	}

	bool operator==(const NamedKey& other) const = default;
};

int gKeyHashes = 0;

struct CountedHashKey
{
	int Id = 0;

	uint64 GetHash() const
	{
		++gKeyHashes;
		return static_cast<uint64>(Id);
	}

	bool operator==(const CountedHashKey& other) const = default;
};

struct CollidingKey
{
	int Id = 0;

	uint64 GetHash() const
	{
		return 0;
	}

	bool operator==(const CollidingKey& other) const = default;
};

struct CastBase
{
	virtual ~CastBase() = default;
};

struct CastDerived : CastBase
{
};

template <typename M, typename... Args>
concept CanTryEmplace = requires(M& map, Args&&... args) { map.TryEmplace(1, std::forward<Args>(args)...); };

static_assert(CanTryEmplace<HashMap<int, CastBase*>, CastDerived*>);
static_assert(!CanTryEmplace<HashMap<int, CastDerived*>, CastBase*>);
static_assert(!CanTryEmplace<HashMap<int, int*>, const int*>);

} // namespace

TEST_CASE("Map matches std::unordered_map over random inserts, finds and erases")
{
	HashMap<uint32, uint32> map;
	std::unordered_map<uint32, uint32> reference;
	std::mt19937 random(1234);

	for (int step = 0; step < 50000; ++step)
	{
		const uint32 key = random() % 4000;
		const uint32 value = random();

		switch (random() % 4)
		{
		case 0:
			map.Set(key, value);
			reference[key] = value;
			break;
		case 1:
			CHECK(map.Erase(key) == (reference.erase(key) == 1));
			break;
		default:
		{
			const auto found = map.Find(key);
			const auto it = reference.find(key);
			REQUIRE((found != map.end()) == (it != reference.end()));

			if (found != map.end())
			{
				CHECK(found->Value == it->second);
			}

			break;
		}
		}
	}

	CHECK(map.Size() == reference.size());

	size_t visited = 0;

	for (const auto& [key, value] : map)
	{
		CHECK(reference.at(key) == value);
		++visited;
	}

	CHECK(visited == reference.size());
}

TEST_CASE("Map Insert keeps, Set overwrites and operator[] default-constructs")
{
	HashMap<int, int> map;

	CHECK(map.Insert(1, 10));
	CHECK_FALSE(map.Insert(1, 20));
	CHECK(map.At(1) == 10);

	CHECK(map.Set(1, 30) == 30);
	CHECK(map.At(1) == 30);

	CHECK(map[2] == 0);
	map[2] = 5;
	CHECK(map.Find(2)->Value == 5);
	CHECK(map.Find(3) == map.end());
	CHECK(map.Contains(2));
	CHECK(map.Size() == 2);
}

TEST_CASE("Map TryEmplace constructs the value only when the key is absent")
{
	gLiveValues = 0;

	{
		HashMap<int, Counted> map;
		InsertResult<Counted> first = map.TryEmplace(1, 7);
		CHECK(first.bInserted);
		CHECK(first.pItem->Value == 7);
		CHECK(gLiveValues == 1);

		InsertResult<Counted> second = map.TryEmplace(1, 8);
		CHECK_FALSE(second.bInserted);
		CHECK(second.pItem == first.pItem);
		CHECK(second.pItem->Value == 7);
		CHECK(gLiveValues == 1);
	}

	CHECK(gLiveValues == 0);
}

TEST_CASE("Map grows its power-of-two bucket count and keeps every entry")
{
	HashMap<int, int> map;
	CHECK(map.BucketCount() == 0);

	for (int key = 0; key < 10000; ++key)
	{
		map.Set(key, key * 2);
		CHECK(IsPowerOfTwo(map.BucketCount()));
		CHECK(map.Size() * 4 <= map.BucketCount() * 3);
	}

	for (int key = 0; key < 10000; ++key)
	{
		CHECK(map.At(key) == key * 2);
	}

	map.Reserve(100000);
	CHECK(map.BucketCount() / 4 * 3 >= 100000);
	CHECK(map.At(9999) == 19998);
}

TEST_CASE("Map values keep their addresses across inserts and erases with either policy")
{
	HashMap<int, int, DynamicAllocator, EHashTablePolicy::NodePooling> pooled;
	HashMap<int, int, DynamicAllocator, EHashTablePolicy::NotPooled> not_pooled;

	int* pooled_value = &pooled[42];
	int* not_pooled_value = &not_pooled[42];
	*pooled_value = 1;
	*not_pooled_value = 2;

	for (int key = 0; key < 5000; ++key)
	{
		if (key != 42)
		{
			pooled.Set(key, key);
			not_pooled.Set(key, key);
		}
	}

	for (int key = 0; key < 5000; key += 2)
	{
		if (key != 42)
		{
			pooled.Erase(key);
			not_pooled.Erase(key);
		}
	}

	CHECK(&pooled.Find(42)->Value == pooled_value);
	CHECK(&not_pooled.Find(42)->Value == not_pooled_value);
	CHECK(*pooled_value == 1);
	CHECK(*not_pooled_value == 2);
}

TEST_CASE("Map destroys every value, including pooled nodes that are reused")
{
	gLiveValues = 0;

	{
		HashMap<int, Counted> map;

		for (int key = 0; key < 1000; ++key)
		{
			map.TryEmplace(key, key);
		}

		for (int key = 0; key < 1000; key += 3)
		{
			map.Erase(key);
		}

		for (int key = 1000; key < 1300; ++key)
		{
			map.TryEmplace(key, key);
		}

		CHECK(gLiveValues == static_cast<int>(map.Size()));

		map.RemoveIf([](const HashMap<int, Counted>::Entry& entry) { return entry.Value.Value % 2 == 0; });
		CHECK(gLiveValues == static_cast<int>(map.Size()));

		HashMap<int, Counted> copy = map;
		CHECK(copy == map);
		CHECK(gLiveValues == static_cast<int>(map.Size() * 2));

		copy.Clear();
		CHECK(copy.IsEmpty());
		CHECK(copy.BucketCount() > 0);
		CHECK(gLiveValues == static_cast<int>(map.Size()));
	}

	CHECK(gLiveValues == 0);
}

TEST_CASE("Map moves steal everything and copies duplicate it")
{
	HashMap<int, int> map = {{1, 10}, {2, 20}, {3, 30}};
	const int* value = &map.Find(2)->Value;

	HashMap<int, int> moved = std::move(map);
	CHECK(map.IsEmpty());
	CHECK(&moved.Find(2)->Value == value);

	HashMap<int, int> copy = moved;
	CHECK(copy == moved);
	CHECK(&copy.Find(2)->Value != value);

	copy.Set(2, 99);
	CHECK_FALSE(copy == moved);

	map = std::move(copy);
	CHECK(map.At(2) == 99);
	CHECK(copy.IsEmpty());
}

TEST_CASE("Map finds string keys by string view and custom keys by GetHash")
{
	HashMap<String, int> strings;
	strings.Set("alpha", 1);
	strings.Set("beta", 2);

	CHECK(strings.Find(StringView("beta"))->Value == 2);
	CHECK(strings.Find(StringView("gamma")) == strings.end());
	CHECK(strings.Erase(StringView("alpha")));
	CHECK(strings.Size() == 1);

	HashMap<NamedKey, int> named;
	named.Set(NamedKey{7}, 70);
	CHECK(named.At(NamedKey{7}) == 70);
}

TEST_CASE("Map spreads aligned pointer keys across its buckets")
{
	HashMap<const void*, int> map;
	alignas(64) static std::byte sBlocks[1024 * 64];

	for (int index = 0; index < 1024; ++index)
	{
		map.Set(&sBlocks[index * 64], index);
	}

	CHECK(map.At(&sBlocks[64 * 500]) == 500);
	CHECK(map.BucketCount() >= 1024);
}

TEST_CASE("Map returns its memory to its allocator")
{
	CountingAllocator::Reset();

	{
		HashMap<int, int, CountingAllocator> pooled;
		HashMap<int, int, CountingAllocator, EHashTablePolicy::NotPooled> not_pooled;

		for (int key = 0; key < 2000; ++key)
		{
			pooled.Set(key, key);
			not_pooled.Set(key, key);
		}

		CHECK(CountingAllocator::sAllocations > CountingAllocator::sFrees);
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("Map iterators go stale when the map changes")
{
	HashMap<int, int> map = {{1, 1}, {2, 2}};
	HashMap<int, int>::Iterator it = map.begin();
	CHECK(it != map.end());

#if CR_ASSERTS
	CHECK_FALSE(it.IsStale());

	map.Set(1, 5);
	CHECK_FALSE(it.IsStale());

	map.Set(3, 3);
	CHECK(it.IsStale());

	it = map.begin();
	map.Erase(3);
	CHECK(it.IsStale());
#endif
}

TEST_CASE("HashMap Find returns an iterator, end when absent, and erases through it")
{
	HashMap<String, int> map = {{"a", 1}, {"b", 2}, {"c", 3}};

	const auto found = map.Find("b");
	REQUIRE(found != map.end());
	CHECK(found->Key == "b");
	CHECK(found->Value == 2);
	CHECK(map.Find("z") == map.end());

	map.Find("a")->Value = 10;
	CHECK(map.At("a") == 10);

	const HashMap<String, int>& const_map = map;
	CHECK(const_map.Find("c")->Value == 3);
	CHECK(const_map.Find("y") == const_map.end());

	map.Erase(map.Find("b"));
	CHECK(map.Size() == 2);
	CHECK(map.Find("b") == map.end());
	CHECK(map.Contains("a"));
}

TEST_CASE("HashMap FindAs looks up by another key type")
{
	HashMap<String, int> map = {{"alpha", 1}};

	CHECK(map.FindAs(StringView("alpha"))->Value == 1);
	CHECK(map.FindAs(StringView("beta")) == map.end());
}

TEST_CASE("HashMap Erase through an iterator unlinks the entry without hashing its key again")
{
	HashMap<CountedHashKey, int> map;

	for (int id = 0; id < 64; ++id)
	{
		map.Set(CountedHashKey{id}, id);
	}

	const auto found = map.Find(CountedHashKey{17});
	REQUIRE(found != map.end());

	gKeyHashes = 0;
	map.Erase(found);

	CHECK(gKeyHashes == 0);
	CHECK(map.Size() == 63);
	CHECK_FALSE(map.Contains(CountedHashKey{17}));
}

TEST_CASE("HashMap Erase returns the next iterator so a walk can erase as it goes")
{
	HashMap<int, int> map;

	for (int id = 0; id < 500; ++id)
	{
		map.Set(id, id * 2);
	}

	size_t visited = 0;

	for (auto it = map.begin(); it != map.end();)
	{
		++visited;

		if (it->Key % 3 == 0)
		{
			it = map.Erase(it);
		}
		else
		{
			++it;
		}
	}

	CHECK(visited == 500);
	CHECK(map.Size() == 333);

	for (int id = 0; id < 500; ++id)
	{
		CHECK(map.Contains(id) == (id % 3 != 0));
	}
}

TEST_CASE("HashMap Erase unlinks the head and the middle and the tail of one chain")
{
	HashMap<CollidingKey, int> map;

	for (int id = 0; id < 5; ++id)
	{
		map.Set(CollidingKey{id}, id);
	}

	Array<int> order;

	for (const auto& [key, value] : map)
	{
		order.PushBack(key.Id);
	}

	REQUIRE(order.Size() == 5);

	auto next = map.Erase(map.Find(CollidingKey{order[2]}));
	REQUIRE(next != map.end());
	CHECK(next->Key.Id == order[3]);

	next = map.Erase(map.Find(CollidingKey{order[0]}));
	REQUIRE(next != map.end());
	CHECK(next->Key.Id == order[1]);

	next = map.Erase(map.Find(CollidingKey{order[4]}));
	CHECK(next == map.end());

	CHECK(map.Size() == 2);
	CHECK(map.Contains(CollidingKey{order[1]}));
	CHECK(map.Contains(CollidingKey{order[3]}));
}

TEST_CASE("HashMap Erase of end erases nothing and returns end")
{
	HashMap<int, int> map = {{1, 1}};

	CHECK(map.Erase(map.end()) == map.end());
	CHECK(map.Size() == 1);
}

#if CR_ASSERTS
TEST_CASE("HashMap asserts when erasing an iterator from another map")
{
	HashMap<int, int> map = {{1, 1}};
	HashMap<int, int> other = {{1, 1}};

	CHECK(Asserts("belongs to another hash table", [&] { map.Erase(other.Find(1)); }));
	CHECK(Asserts("belongs to another hash table", [&] { map.Erase(HashMap<int, int>::ConstIterator()); }));
	CHECK_FALSE(Asserts("belongs to another hash table", [&] { map.Erase(map.Find(1)); }));
}
#endif

TEST_CASE("HashMap Find on an empty map returns end")
{
	HashMap<int, int> map;
	const HashMap<int, int>& const_map = map;

	CHECK(map.BucketCount() == 0);
	CHECK(map.Find(1) == map.end());
	CHECK(const_map.Find(1) == const_map.end());

	map.Set(1, 1);
	map.Clear();
	CHECK(map.BucketCount() != 0);
	CHECK(map.Find(1) == map.end());

	HashMap<String, int> strings;
	CHECK(strings.Find("a") == strings.end());
	CHECK(strings.FindAs(StringView("a")) == strings.end());
}

TEST_CASE("HashMap walks on from a found iterator through the remaining buckets")
{
	HashMap<int, int> map;

	for (int id = 0; id < 100; ++id)
	{
		map.Set(id * 7, id);
	}

	Array<int> order;

	for (const auto& [key, value] : map)
	{
		order.PushBack(key);
	}

	REQUIRE(order.Size() == 100);

	const HashMap<int, int>& const_map = map;

	for (size_t start = 0; start < order.Size(); ++start)
	{
		size_t index = start;

		for (auto it = map.Find(order[start]); it != map.end(); ++it)
		{
			REQUIRE(index < order.Size());
			CHECK(it->Key == order[index++]);
		}

		CHECK(index == order.Size());

		index = start;

		for (auto it = const_map.Find(order[start]); it != const_map.end(); ++it)
		{
			REQUIRE(index < order.Size());
			CHECK(it->Key == order[index++]);
		}

		CHECK(index == order.Size());
	}
}

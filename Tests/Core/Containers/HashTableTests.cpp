// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Containers/HashTable.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Shared/DeathTest.hpp>

#include <concepts>
#include <type_traits>

namespace {

using namespace CR;

struct NodeData
{
	String Name;
	int Depth = 0;

	const String& GetName() const
	{
		return Name;
	}

	int GetDepth() const
	{
		return Depth;
	}
};

const String& NameOf(const NodeData& node)
{
	return node.Name;
}

using NodeByMember = HashTable<NodeData, &NodeData::Name>;
using NodeByGetter = HashTable<NodeData, &NodeData::GetName>;
using NodeByFunction = HashTable<NodeData, &NameOf>;
using NodeByDepth = HashTable<NodeData, &NodeData::GetDepth, DynamicAllocator, EHashTablePolicy::NotPooled>;

static_assert(std::is_same_v<NodeByMember::KeyType, String>);
static_assert(std::is_same_v<NodeByGetter::KeyType, String>);
static_assert(std::is_same_v<NodeByFunction::KeyType, String>);
static_assert(std::is_same_v<NodeByDepth::KeyType, int>);
static_assert(std::is_same_v<HashSet<int>::KeyType, int>);
static_assert(std::is_same_v<HashMap<String, int>::KeyType, String>);

template <typename Set>
concept HandsOutMutableElements = requires(Set& set, const int& key) {
	{ set.TryGet(key) } -> std::same_as<int*>;
} || requires(Set& set, const int& key) {
	{ set.At(key) } -> std::same_as<int&>;
} || requires(Set& set, const int& key) {
	{ set.Set(key) } -> std::same_as<InsertResult<int>>;
} || requires(Set& set) {
	{ set.Emplace(1) } -> std::same_as<InsertResult<int>>;
};

static_assert(!HandsOutMutableElements<HashSet<int>>);
static_assert(HandsOutMutableElements<HashTable<int, &KeyBy_Identity<int>>>);

template <typename Table>
void CheckKeyedTable()
{
	Table table;

	CHECK(table.Insert(NodeData{"root", 0}).bInserted);
	CHECK(table.Insert(NodeData{"child", 1}).bInserted);
	CHECK(table.Emplace(NodeData{"leaf", 2}).bInserted);

	const InsertResult<NodeData> again = table.Insert(NodeData{"child", 5});
	CHECK_FALSE(again.bInserted);
	CHECK(again.pItem->Depth == 1);
	CHECK(table.Size() == 3);

	CHECK(table.Find(String("child"))->Depth == 1);
	CHECK(table.Find(String("missing")) == table.end());
	CHECK(table.Contains(String("leaf")));

	CHECK(table.FindAs(StringView("root"))->Depth == 0);
	CHECK(table.FindAs("leaf")->Depth == 2);
	CHECK(table.Find("leaf")->Depth == 2);
	CHECK(table.FindAs(StringView("nope")) == table.end());

	CHECK(table.TryGet(String("root")) != nullptr);
	CHECK(table.TryGet(String("nope")) == nullptr);
	CHECK(table.At(String("leaf")).Depth == 2);

	const Table& const_table = table;
	CHECK(const_table.Find(String("root"))->Depth == 0);
	CHECK(const_table.FindAs(StringView("child"))->Depth == 1);

	const InsertResult<NodeData> replaced = table.Set(NodeData{"child", 8});
	CHECK_FALSE(replaced.bInserted);
	CHECK(table.At(String("child")).Depth == 8);

	CHECK(table.Set(NodeData{"extra", 3}).bInserted);
	CHECK(table.Size() == 4);

	CHECK(table.Erase(String("root")));
	CHECK(table.Erase(StringView("extra")));
	CHECK_FALSE(table.Contains(String("root")));
	CHECK(table.Size() == 2);
}

} // namespace

TEST_CASE("HashTable keyed by a member finds by key and with FindAs")
{
	CheckKeyedTable<NodeByMember>();
}

TEST_CASE("HashTable keyed by a const member function finds by key and with FindAs")
{
	CheckKeyedTable<NodeByGetter>();
}

TEST_CASE("HashTable keyed by a free function finds by key and with FindAs")
{
	CheckKeyedTable<NodeByFunction>();
}

TEST_CASE("HashTable keyed by a function returning a value finds by that value")
{
	NodeByDepth table;

	for (int depth = 0; depth < 100; ++depth)
	{
		CHECK(table.Insert(NodeData{"node", depth}).bInserted);
	}

	CHECK(table.Size() == 100);
	CHECK(table.Find(42)->Depth == 42);
	CHECK_FALSE(table.Insert(NodeData{"other", 42}).bInserted);
	CHECK(table.Find(42)->Name == "node");
	CHECK(table.RemoveIf([](const NodeData& node) { return node.Depth % 2 == 0; }) == 50);
	CHECK(table.Size() == 50);
}

TEST_CASE("HashTable RemoveIf takes a member function pointer")
{
	struct Flagged
	{
		int Id = 0;
		bool bDead = false;

		bool IsDead() const
		{
			return bDead;
		}
	};

	HashTable<Flagged, &Flagged::Id> table;

	for (int id = 0; id < 10; ++id)
	{
		table.Insert(Flagged{id, id < 4});
	}

	CHECK(table.RemoveIf(&Flagged::IsDead) == 4);
	CHECK(table.RemoveIf(&Flagged::bDead) == 0);
	CHECK(table.Size() == 6);
	CHECK_FALSE(table.Contains(0));
	CHECK(table.Contains(9));
}

TEST_CASE("HashSet hands out its elements read-only")
{
	HashSet<int> set = {1, 2, 3};

	REQUIRE(set.TryGet(1) != nullptr);
	CHECK(*set.TryGet(1) == 1);
	CHECK(set.TryGet(4) == nullptr);
	CHECK(set.At(2) == 2);

	CHECK_FALSE(set.Set(2));
	CHECK(set.Set(5));
	CHECK(set.Emplace(6));
	CHECK_FALSE(set.Emplace(6));
	CHECK(set.Size() == 5);

	for (const int value : {1, 2, 3, 5, 6})
	{
		CHECK(set.Contains(value));
	}
}

TEST_CASE("HashTable At asserts on a missing key")
{
	NodeByMember table;
	table.Insert(NodeData{"present", 0});

#	if CR_ASSERTS
	CHECK(Asserts("no element for the key", [&] { (void)table.At(String("missing")); }));
	CHECK_FALSE(Asserts("no element for the key", [&] { (void)table.At(String("present")); }));
#	endif
}

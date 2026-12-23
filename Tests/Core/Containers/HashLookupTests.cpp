// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/HashMap.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Containers/String.hpp>
#include <Shared/CountingAllocator.hpp>

#include <cmath>
#include <limits>

namespace {

using namespace CR;

template <typename C, typename Key>
concept CanFind = requires(C& container, const Key& key) {
	container.Find(key);
	container.FindAs(key);
};

template <typename C, typename Key>
concept CanContain = requires(const C& container, const Key& key) { container.Contains(key); };

static_assert(HashesLike<String, StringView>);
static_assert(HashesLike<String, const char*>);
static_assert(HashesLike<String, char[6]>);
static_assert(HashesLike<StringView, String>);
static_assert(HashesLike<int, int>);

static_assert(!HashesLike<double, int>);
static_assert(!HashesLike<uint32, int>);
static_assert(!HashesLike<String, int>);
static_assert(!HashesLike<const void*, const char*>);

static_assert(CanFind<HashMap<String, int>, const char*>);
static_assert(CanFind<HashMap<String, int>, StringView>);
static_assert(CanFind<HashSet<String>, const char*>);
static_assert(!CanFind<HashMap<String, int>, int>);
static_assert(!CanFind<HashMap<int, int>, String>);
static_assert(!CanContain<HashSet<uint64>, int*>);

} // namespace

TEST_CASE("Lookups by a type that converts to the key convert first and find the element")
{
	HashMap<double, int> doubles;
	doubles.Set(1.0, 1);
	CHECK(doubles.Find(1) != doubles.end());
	CHECK(doubles.Contains(1));

	HashMap<uint32, int> unsigned_keys;
	unsigned_keys.Set(0xFFFFFFFFu, 7);
	int minus_one = -1;
	CHECK(unsigned_keys.At(minus_one) == 7);
	CHECK(unsigned_keys.Erase(minus_one));
}

TEST_CASE("String-keyed containers find by views, C strings and literals")
{
	HashMap<String, int> map;
	map.Set("alpha", 1);
	map.Set("beta", 2);

	const char* key = "alpha";
	char buffer[] = "beta";

	CHECK(map.FindAs(key)->Value == 1);
	CHECK(map.At("beta") == 2);
	CHECK(map.At(buffer) == 2);
	CHECK(map.Contains(StringView("alpha")));
	CHECK(map.Erase(key));
	CHECK_FALSE(map.Contains(key));

	HashSet<String> set = {"x", "y"};
	CHECK(set.Contains("x"));
	CHECK(*set.FindAs(StringView("y")) == "y");

	HashMap<StringView, int> views;
	views.Set("view", 3);
	CHECK(views.At(String("view")) == 3);
	CHECK(views.At("view") == 3);
}

TEST_CASE("Looking up a long string key by a literal or view builds no String")
{
	using LongString = BasicString<CountingAllocator>;
	const char* text = "a key far too long to fit in any inline storage";
	const StringView view(text);

	HashMap<LongString, int> map;
	map.Set(text, 5);
	HashSet<LongString> set = {LongString(text)};
	const HashMap<LongString, int>& const_map = map;

	CountingAllocator::Reset();

	CHECK(map.At("a key far too long to fit in any inline storage") == 5);
	CHECK(map.Contains(view));
	CHECK(map.Find("a key far too long to fit in any inline storage")->Value == 5);
	CHECK(map.Find(view)->Value == 5);
	CHECK(map.Find(text)->Value == 5);
	CHECK(const_map.Find("a key far too long to fit in any inline storage")->Value == 5);
	CHECK(map.Find("a key far too long to be in the map at all, so it misses") == map.end());
	CHECK(set.Find("a key far too long to fit in any inline storage") != set.end());
	CHECK(set.Find(view) != set.end());

	CHECK(CountingAllocator::sAllocations == 0);
}

TEST_CASE("Every declared lookup pair hashes equal values the same")
{
	const String text = "pair";
	const uint64 expected = ComputeHash(text);
	const char* c_string = "pair";
	char buffer[] = "pair";

	CHECK(ComputeHash(ToLookupKey<String>(StringView("pair"))) == expected);
	CHECK(ComputeHash(ToLookupKey<String>(c_string)) == expected);
	CHECK(ComputeHash(ToLookupKey<String>(buffer)) == expected);
	CHECK(ComputeHash(ToLookupKey<String>("pair")) == expected);
	CHECK(ComputeHash(ToLookupKey<String>(BasicString<InlineAllocator<4>>("pair"))) == expected);
	CHECK(ComputeHash(ToLookupKey<StringView>(text)) == expected);
	CHECK(ComputeHash(ToLookupKey<StringView>(c_string)) == expected);
}

TEST_CASE("A NaN float key finds itself in the hash containers")
{
	const float32 nan = std::numeric_limits<float32>::quiet_NaN();
	HashSet<float32> set;

	CHECK(set.Insert(nan));
	CHECK_FALSE(set.Insert(nan));
	CHECK(set.Size() == 1);
	CHECK(set.Contains(nan));

	HashMap<float32, int> map;
	map.Set(nan, 1);
	map.Set(nan, 2);
	CHECK(map.Size() == 1);
	CHECK(map.Erase(nan));
	CHECK(map.Size() == 0);
}

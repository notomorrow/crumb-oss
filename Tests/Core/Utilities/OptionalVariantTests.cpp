// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/String.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Core/Utilities/Variant.hpp>

#include <Shared/DeathTest.hpp>

#include <type_traits>
#include <utility>

namespace {

using namespace CR;

int gLiveCounted = 0;

struct Counted
{
	int Value = 0;

	explicit Counted(int value) : Value(value)
	{
		++gLiveCounted;
	}

	Counted(const Counted& other) : Value(other.Value)
	{
		++gLiveCounted;
	}

	Counted(Counted&& other) noexcept : Value(other.Value)
	{
		++gLiveCounted;
	}

	Counted& operator=(const Counted&) = default;
	Counted& operator=(Counted&&) = default;

	~Counted()
	{
		--gLiveCounted;
	}

	bool operator==(const Counted&) const = default;
};

constexpr Optional<int> HalfIfEven(int value)
{
	if (value % 2 != 0)
	{
		return {};
	}

	return value / 2;
}

struct NoAssign
{
	const int Value;
};

struct Assigns
{
	int Value = 0;
	int Constructions = 1;
	int Assignments = 0;

	explicit Assigns(int value) : Value(value) {}

	Assigns(const Assigns& other) : Value(other.Value), Constructions(other.Constructions + 1) {}

	Assigns& operator=(const Assigns& other)
	{
		Value = other.Value;
		++Assignments;

		return *this;
	}

	bool operator==(const Assigns& other) const
	{
		return Value == other.Value;
	}
};

struct NotHashable
{
	bool operator==(const NotHashable&) const = default;
};

struct NotComparable
{
};


struct Poisoned
{
	int Value = 0;

	explicit Poisoned(int value) : Value(value) {}

	Poisoned(const Poisoned& other) : Value(other.Value) {}

	Poisoned& operator=(const Poisoned& other) = delete;

	~Poisoned()
	{
		Value = -1;
	}

	bool operator==(const Poisoned&) const = default;
};

Optional<String> MakeName()
{
	return "abc";
}


struct NonMovable
{
	explicit NonMovable(int value) : Value(value) {}

	NonMovable(const NonMovable&) = delete;
	NonMovable& operator=(const NonMovable&) = delete;

	int Value = 0;
};

} // namespace

TEST_CASE("An optional holds a value or nothing")
{
	Optional<String> name;
	CHECK_FALSE(name.HasValue());
	CHECK(name.Empty());
	CHECK(name.TryGet() == nullptr);
	CHECK(name.GetOr(String("none")) == "none");
	CHECK(name.GetOr([]() { return String("made"); }) == "made");

	name = String("set");
	CHECK(name.HasValue());
	CHECK(name.Any());
	CHECK(*name == "set");
	CHECK(name->Size() == 3);
	CHECK(name == String("set"));

	name.Set(String("again"));
	CHECK(name.Get() == "again");

	name.Unset();
	CHECK_FALSE(name);

	String source("pointed");
	CHECK(Optional<String>(&source).Get() == "pointed");
	CHECK_FALSE(Optional<String>(static_cast<String*>(nullptr)).HasValue());

	static_assert(HalfIfEven(8).Get() == 4);
	static_assert(!HalfIfEven(7).HasValue());
	CHECK(HalfIfEven(6) == 3);

#if CR_ASSERTS
	CHECK(Asserts("Optional has no value", []() { (void)(Optional<int>().Get()); }));
#endif
}

TEST_CASE("An optional builds and destroys its value exactly once")
{
	gLiveCounted = 0;

	{
		Optional<Counted> first;
		first.Emplace(1);
		CHECK(gLiveCounted == 1);

		Optional<Counted> copy = first;
		Optional<Counted> moved = std::move(copy);
		CHECK(gLiveCounted == 2);
		CHECK_FALSE(copy.HasValue());
		CHECK(moved == first);

		first = Optional<Counted>();
		CHECK(gLiveCounted == 1);
	}

	CHECK(gLiveCounted == 0);

	int target = 5;
	Optional<int&> reference(target);
	*reference = 9;
	CHECK(target == 9);
	CHECK_FALSE(Optional<int&>().HasValue());
}

TEST_CASE("A variant holds one of its types and reports which")
{
	Variant<int, String, float> value;
	CHECK_FALSE(value.IsValid());
	CHECK(value.GetTypeIndex() == -1);

	value.Set(String("text"));
	CHECK(value.Is<String>());
	CHECK_FALSE(value.Is<int>());
	CHECK(value.GetTypeIndex() == 1);
	CHECK(value.Get<String>() == "text");
	CHECK(value.TryGet<int>() == nullptr);
	CHECK(value.TryGet<int>(7) == 7);

	value = 3;
	CHECK(value.Is<int>());

	int out = 0;
	CHECK(value.Get(&out));
	CHECK(out == 3);
	float unused = 0.0f;
	CHECK_FALSE(value.Get(&unused));

	Variant<int, String, float> copy = value;
	CHECK(copy == value);
	copy.Emplace<float>(1.5f);
	CHECK_FALSE(copy == value);

	int visited = 0;
	value.Visit([&visited]<class T>(const T& held) {
		if constexpr (std::is_same_v<T, int>)
		{
			visited = held;
		}
	});
	CHECK(visited == 3);

	value.Reset();
	CHECK_FALSE(value);

#if CR_ASSERTS
	CHECK(Asserts("Variant does not hold this type", [&]() { (void)(copy.Get<int>()); }));
#endif
}

TEST_CASE("A variant builds and destroys its value exactly once")
{
	gLiveCounted = 0;

	{
		Variant<int, Counted> value;
		value.Emplace<Counted>(4);
		CHECK(gLiveCounted == 1);

		Variant<int, Counted> moved = std::move(value);
		CHECK(gLiveCounted == 2);
		CHECK(moved.Get<Counted>().Value == 4);
		CHECK(value.Is<Counted>());

		Variant<int, Counted> copied = moved;
		CHECK(gLiveCounted == 3);

		copied = 5;
		CHECK(gLiveCounted == 2);
	}

	CHECK(gLiveCounted == 0);
}

TEST_CASE("A variant's Is ignores const and is false for every type while empty")
{
	Variant<int, float> empty;
	CHECK_FALSE(empty.Is<int>());
	CHECK_FALSE(empty.Is<double>());
	CHECK(empty.TryGet<double>() == nullptr);

	Variant<int, float> held(1);
	CHECK(held.Is<const int>());
	CHECK(held.Is<const int&>());
	CHECK_FALSE(held.Is<double>());
}

TEST_CASE("An optional of a type that can't be assigned can still be set and assigned")
{
	Optional<NoAssign> first(NoAssign{1});
	Optional<NoAssign> second(NoAssign{2});
	second = first;
	CHECK(second.Get().Value == 1);

	second.Set(NoAssign{3});
	CHECK(second.Get().Value == 3);
}

TEST_CASE("Setting an optional from its own value reads it before the rebuild")
{
	Optional<String> name(String("a text long enough to leave the twenty-three byte inline buffer"));
	name.Set(name.Get());
	CHECK(name.Get() == "a text long enough to leave the twenty-three byte inline buffer");

	name.Emplace(name.Get());
	CHECK(name.Get() == "a text long enough to leave the twenty-three byte inline buffer");

	Optional<Poisoned> held(Poisoned(4));
	held.Set(held.Get());
	CHECK(held.Get().Value == 4);

	held.Emplace(held.Get());
	CHECK(held.Get().Value == 4);
}

TEST_CASE("Moving an optional leaves the source empty")
{
	Optional<String> source(String("moved"));
	Optional<String> target(std::move(source));
	CHECK(target.Get() == "moved");
	CHECK_FALSE(source.HasValue());

	Optional<String> assigned;
	assigned = std::move(target);
	CHECK(assigned.Get() == "moved");
	CHECK(target.Empty());

	int value = 1;
	Optional<int&> reference(value);
	Optional<int&> moved_reference(std::move(reference));
	CHECK(moved_reference.HasValue());
	CHECK_FALSE(reference.HasValue());
}

TEST_CASE("An optional converts from what its type converts from and hashes as its value")
{
	CHECK(MakeName().Get() == "abc");

	Optional<String> name;
	name = "def";
	CHECK(name.Get() == "def");

	CHECK(Optional<int>(7).GetHash() == ComputeHash(7));
	CHECK(Optional<int>().GetHash() == 0);
	CHECK(Optional<int>(5).GetOr(9) == 5);
	CHECK(Optional<int>().GetOr(9) == 9);
	CHECK(Optional<String>().GetOr(String("fallback")) == "fallback");
	CHECK(Optional<String>(String("kept")).GetOr(String("fallback")) == "kept");

	static_assert(IsHashable<Optional<int>>);
	static_assert(!IsHashable<Optional<NotHashable>>);
	static_assert(std::equality_comparable<Optional<int>>);
	static_assert(!std::equality_comparable<Optional<NotComparable>>);
}

TEST_CASE("An optional reference has GetOr, comparison, hashing and Emplace")
{
	int value = 4;
	int fallback = 8;
	Optional<int&> empty;
	Optional<int&> held(value);

	CHECK(empty.Empty());
	CHECK(held.Any());
	CHECK(&empty.GetOr(fallback) == &fallback);
	CHECK(&held.GetOr(fallback) == &value);
	CHECK(empty.GetOr(3) == 3);
	CHECK(held == 4);
	CHECK_FALSE(empty == 4);
	CHECK(held.GetHash() == ComputeHash(4));
	CHECK(empty.GetHash() == 0);

	const Optional<int&> constant(value);
	static_assert(std::is_same_v<decltype(constant.Get()), const int&>);

	empty.Emplace(fallback);
	CHECK(empty.Get() == 8);
}

TEST_CASE("A moved variant keeps its moved-from value and two empty variants are unequal")
{
	Variant<int, String> source(String("moved"));
	Variant<int, String> target(std::move(source));
	CHECK(target.Get<String>() == "moved");
	CHECK(source.Is<String>());

	CHECK_FALSE(Variant<int, String>() == Variant<int, String>());
	CHECK(Variant<int, String>(3) == Variant<int, String>(3));

	CHECK(Variant<int, String>(7).GetHash() == ComputeHash(7));
	CHECK(Variant<int, String>().GetHash() == 0);

	static_assert(!std::equality_comparable<Variant<int, NotComparable>>);
	static_assert(!IsHashable<Variant<int, NotHashable>>);
}

TEST_CASE("A variant assigns in place when both hold the same type")
{
	Variant<int, Assigns> first(Assigns(1));
	Variant<int, Assigns> second(Assigns(2));
	const int constructions = first.Get<Assigns>().Constructions;

	first = second;
	CHECK(first.Get<Assigns>().Value == 2);
	CHECK(first.Get<Assigns>().Assignments == 1);
	CHECK(first.Get<Assigns>().Constructions == constructions);

	first.Set(Assigns(3));
	CHECK(first.Get<Assigns>().Value == 3);
	CHECK(first.Get<Assigns>().Assignments == 0);
}

TEST_CASE("A variant switches between non-trivial types and sets itself from its own value")
{
	gLiveCounted = 0;

	{
		Variant<String, Counted> value(String("text"));
		value.Emplace<Counted>(5);
		CHECK(value.Get<Counted>().Value == 5);
		CHECK(gLiveCounted == 1);

		value.Set(String("a text long enough to leave the twenty-three byte inline buffer"));
		CHECK(gLiveCounted == 0);
		CHECK(value.Get<String>() == "a text long enough to leave the twenty-three byte inline buffer");

		value.Set(value.Get<String>());
		CHECK(value.Get<String>() == "a text long enough to leave the twenty-three byte inline buffer");

		value.Emplace<String>(value.Get<String>());
		CHECK(value.Get<String>() == "a text long enough to leave the twenty-three byte inline buffer");
	}

	CHECK(gLiveCounted == 0);

	{
		Variant<int, Poisoned> poisoned(Poisoned(6));
		poisoned.Set(poisoned.Get<Poisoned>());
		CHECK(poisoned.Get<Poisoned>().Value == 6);
	}
}

TEST_CASE("A variant has a type table and rvalue overloads")
{
	using Value = Variant<int, String>;
	static_assert(Value::kTypeCount == 2);
	static_assert(Value::kInvalidTypeIndex == -1);
	static_assert(IsVariant<Value>);
	static_assert(!IsVariant<int>);
	static_assert(!IsVariant<const Value>);
	static_assert(!IsVariant<Value&>);
	static_assert(!IsVariant<Optional<Value>>);

	static_assert(std::is_same_v<decltype(std::declval<Value&&>().template GetUnchecked<String>()), String>);

	Value number(4);
	static_assert(std::is_same_v<decltype(number.TryGet(9)), int>);
	const int fallback = number.TryGet(9);
	CHECK(fallback == 4);
	CHECK(Value(String("s")).TryGet(9) == 9);

	Value taken(String("taken"));
	CHECK(std::move(taken).GetUnchecked<String>() == "taken");
	CHECK(taken.Get<String>().IsEmpty());

	String moved_out;
	Value(String("visited")).Visit([&]<class T>(T&& held) {
		static_assert(!std::is_lvalue_reference_v<T>);

		if constexpr (std::is_same_v<std::remove_cvref_t<T>, String>)
		{
			moved_out = std::forward<T>(held);
		}
	});
	CHECK(moved_out == "visited");

	Value visited(String("gone"));
	bool emptied = false;
	std::move(visited).Visit([&]<class T>(T&& held) {
		using Held = std::remove_cvref_t<T>;

		if constexpr (std::is_same_v<Held, String>)
		{
			CHECK(held == "gone");
			emptied = visited.Get<String>().IsEmpty();
		}
		else
		{
			CHECK(std::is_same_v<Held, int>);
		}
	});
	CHECK(emptied);
	CHECK(visited.Is<String>());
}

TEST_CASE("A variant emplaces a type that can't be moved")
{
	Variant<int, NonMovable> value(3);
	value.Emplace<NonMovable>(7);

	CHECK(value.Get<NonMovable>().Value == 7);
}

TEST_CASE("GetOr on a temporary Optional returns a value, not a reference into it")
{
	const String fallback("fallback");

	using FromTemporary = decltype(std::declval<Optional<String>>().GetOr(fallback));
	CHECK_FALSE(std::is_reference_v<FromTemporary>);

	CHECK(Optional<String>().GetOr(fallback) == "fallback");
	CHECK(Optional<String>(String("held")).GetOr(fallback) == "held");
}

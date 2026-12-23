// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/String.hpp>
#include <Core/Utilities/Tuple.hpp>

namespace {

using namespace CR;

struct MoveCount
{
	int Copies = 0;
	int Moves = 0;

	MoveCount() = default;

	MoveCount(const MoveCount& other) : Copies(other.Copies + 1), Moves(other.Moves) {}

	MoveCount(MoveCount&& other) noexcept : Copies(other.Copies), Moves(other.Moves + 1) {}

	MoveCount& operator=(const MoveCount& other)
	{
		Copies = other.Copies + 1;
		Moves = other.Moves;

		return *this;
	}

	MoveCount& operator=(MoveCount&& other) noexcept
	{
		Copies = other.Copies;
		Moves = other.Moves + 1;

		return *this;
	}
};

} // namespace

TEST_CASE("A tuple holds its elements by index and by type")
{
	Tuple<int, float, String> tuple(1, 2.5f, String("three"));

	CHECK(tuple.Size() == 3);
	CHECK(TupleSize<decltype(tuple)>::value == 3);
	CHECK(tuple.GetElement<0>() == 1);
	CHECK(tuple.GetElement<1>() == 2.5f);
	CHECK(tuple.GetElement<String>() == "three");

	tuple.GetElement<int>() = 7;
	CHECK(tuple.GetElement<0>() == 7);

	static_assert(std::is_same_v<TupleElement<2, int, float, String>::Type, String>);
	static_assert(std::is_same_v<TupleElement_Tuple<1, decltype(tuple)>::Type, float>);
	static_assert(FindTypeElementIndex<float, decltype(tuple)>::value == 1);
	static_assert(IsInTuple<String, decltype(tuple)>);
	static_assert(!IsInTuple<double, decltype(tuple)>);
}

TEST_CASE("Tuples compare element by element")
{
	CHECK(MakeTuple(1, 2) == MakeTuple(1, 2));
	CHECK_FALSE(MakeTuple(1, 2) == MakeTuple(1, 3));
	CHECK(MakeTuple(1, 2) < MakeTuple(1, 3));
	CHECK(MakeTuple(0, 9) < MakeTuple(1, 0));
	CHECK(MakeTuple(2, 0) > MakeTuple(1, 9));
	CHECK(MakeTuple(1, 2) <= MakeTuple(1, 2));
	CHECK(MakeTuple(1, 2) >= MakeTuple(1, 2));
}

TEST_CASE("Tie assigns through references and structured bindings unpack a tuple")
{
	int count = 0;
	String name;
	Tie(count, name) = MakeTuple(4, String("four"));

	CHECK(count == 4);
	CHECK(name == "four");

	auto [number, text] = MakeTuple(5, String("five"));
	CHECK(number == 5);
	CHECK(text == "five");

	const Tuple<int, int> pair(8, 9);
	const auto& [left, right] = pair;
	CHECK(left + right == 17);
}

TEST_CASE("Apply calls a function with the elements, and tuples concatenate")
{
	const auto sum = Apply([](int a, int b, int c) { return a + b + c; }, MakeTuple(1, 2, 3));
	CHECK(sum == 6);

	String moved("moved");
	Apply([](String&& value) { CHECK(value == "moved"); }, ForwardAsTuple(std::move(moved)));

	const auto joined = ConcatTuples(MakeTuple(1, 2.0f), MakeTuple(String("x")));
	CHECK(joined.Size() == 3);
	CHECK(joined.GetElement<2>() == "x");
	static_assert(std::is_same_v<std::remove_cvref_t<decltype(joined)>, Tuple<int, float, String>>);
}

TEST_CASE("A one-element tuple copies from a non-const tuple")
{
	Tuple<int> tuple(1);
	Tuple<int> copy = tuple;
	CHECK(copy.GetElement<0>() == 1);

	int value = 2;
	Tuple<int&> tied = Tie(value);
	Tuple<int&> tied_copy = tied;
	tied_copy.GetElement<0>() = 3;
	CHECK(value == 3);
}

TEST_CASE("Tuple's <= and >= compare lexicographically, not element by element")
{
	CHECK_FALSE(MakeTuple(1, 5) <= MakeTuple(1, 3));
	CHECK(MakeTuple(1, 3) <= MakeTuple(1, 5));
	CHECK(MakeTuple(2, 0) >= MakeTuple(1, 9));
	CHECK_FALSE(MakeTuple(1, 9) >= MakeTuple(2, 0));
	CHECK(MakeTuple(0, 9) <= MakeTuple(1, 0));
}

TEST_CASE("A tuple has a size and IsTuple and const rvalue get and moves through Tie")
{
	using Pair = Tuple<int, String>;
	static_assert(Pair::kSize == 2);
	static_assert(IsTuple<Pair>::value);
	static_assert(!IsTuple<int>::value);
	static_assert(std::is_same_v<IsTuple<Pair>::TypeAtIndex<1>, String>);
	CHECK(Pair(1, String("a")).Size() == 2);

	const Pair constant(1, String("a"));
	static_assert(std::is_same_v<decltype(get<1>(std::move(constant))), const String&&>);

	int number = 0;
	MoveCount target;
	Tie(number, target) = MakeTuple(4, MoveCount());
	CHECK(number == 4);
	CHECK(target.Copies == 0);
}

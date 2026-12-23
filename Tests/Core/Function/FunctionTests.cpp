// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Function.hpp>
#include <Core/Memory/UniquePtr.hpp>
#include <Shared/CountingAllocator.hpp>
#include <Shared/DeathTest.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <type_traits>

namespace {

using namespace CR;

static_assert(sizeof(FunctionRef<void()>) == 2 * sizeof(void*));
static_assert(std::is_trivially_copyable_v<FunctionRef<void()>>);
static_assert(!std::is_copy_constructible_v<Function<void()>>);
static_assert(std::is_nothrow_move_constructible_v<Function<void()>>);
static_assert(std::is_nothrow_move_assignable_v<Function<void()>>);
static_assert(std::is_constructible_v<Function<int(int)>, int (*)(int)>);
static_assert(!std::is_constructible_v<Function<int(int)>, int (*)(int, int)>);
static_assert(!std::is_constructible_v<Function<void()>, int>);

int Twice(int value)
{
	return value * 2;
}

struct Counts
{
	int Constructed = 0;
	int Destroyed = 0;
};


template <size_t Padding>
struct Tracked
{
	explicit Tracked(Counts& counts) : pCounts(&counts)
	{
		++pCounts->Constructed;
	}

	Tracked(const Tracked& other) : pCounts(other.pCounts)
	{
		++pCounts->Constructed;
	}

	Tracked(Tracked&& other) noexcept : pCounts(other.pCounts)
	{
		++pCounts->Constructed;
	}

	~Tracked()
	{
		++pCounts->Destroyed;
	}

	Tracked& operator=(const Tracked&) = delete;

	const void* operator()() const
	{
		return this;
	}

	Counts* pCounts;
	char Bytes[Padding] = {};
};

struct alignas(64) OverAligned
{
	int Value = 7;
	char Fill[60] = {};

	int operator()() const
	{
		return Value + static_cast<int>(reinterpret_cast<uintptr_t>(this) % 64);
	}
};

template <typename F>
bool LivesIn(const Function<const void*()>& function, const F& object)
{
	const auto* address = static_cast<const std::byte*>(function());
	const auto* start = reinterpret_cast<const std::byte*>(&object);

	return address >= start && address < start + sizeof(object);
}

} // namespace

TEST_CASE("An empty Function is false and a filled one is true")
{
	Function<int()> empty;
	CHECK_FALSE(empty);
	CHECK_FALSE(empty.IsValid());
	CHECK_FALSE(Function<int()>(nullptr));

	Function<int()> filled = [] {
		return 5;
	};
	CHECK(filled);
	CHECK(filled() == 5);

	filled.Reset();
	CHECK_FALSE(filled);
}

TEST_CASE("Function passes arguments and returns values")
{
	Function<std::string(const std::string&, int)> join = [](const std::string& text, int count) {
		std::string result;

		for (int index = 0; index < count; ++index)
		{
			result += text;
		}

		return result;
	};

	CHECK(join("ab", 3) == "ababab");

	Function<int(int)> from_pointer = &Twice;
	CHECK(from_pointer(21) == 42);

	int (*null_pointer)(int) = nullptr;
	CHECK_FALSE(Function<int(int)>(null_pointer));
}

TEST_CASE("Function converts a returned value and discards one for void")
{
	Function<double()> widen = [] {
		return 3;
	};
	CHECK(widen() == 3.0);

	int calls = 0;
	Function<void()> discard = [&] {
		return ++calls;
	};
	discard();
	CHECK(calls == 1);
}

TEST_CASE("Function runs a mutable lambda and keeps its state")
{
	Function<int()> counter = [count = 0]() mutable {
		return ++count;
	};
	CHECK(counter() == 1);
	CHECK(counter() == 2);

	const Function<int()>& view = counter;
	CHECK(view() == 3);
}

TEST_CASE("Function keeps a small callable inside itself and destroys it once")
{
	Counts counts;
	{
		Function<const void*()> function = Tracked<8>(counts);
		CHECK(LivesIn(function, function));
		CHECK(counts.Constructed - counts.Destroyed == 1);
	}

	CHECK(counts.Constructed == counts.Destroyed);
}

TEST_CASE("Function keeps a 16-aligned callable such as a math capture inside itself")
{
	struct alignas(16) Aligned16
	{
		float Values[4] = {};

		const void* operator()() const
		{
			return this;
		}
	};

	Function<const void*()> function = Aligned16();
	CHECK(LivesIn(function, function));
}

TEST_CASE("Wrapping an empty Function of another signature gives an empty Function")
{
	Function<int()> empty;
	Function<void()> wrapped = std::move(empty);
	CHECK_FALSE(wrapped);

	Function<int()> filled = []() {
		return 3;
	};
	Function<void()> wrapped_filled = std::move(filled);
	CHECK(wrapped_filled);
}

struct MoveOnlyCallable
{
	MoveOnlyCallable() = default;
	MoveOnlyCallable(MoveOnlyCallable&&) = default;
	MoveOnlyCallable(const MoveOnlyCallable&) = delete;

	void operator()() const {}
};

static_assert(std::is_constructible_v<Function<void()>, MoveOnlyCallable>);
static_assert(!std::is_constructible_v<Function<void()>, MoveOnlyCallable&>);

TEST_CASE("Function puts a large callable on the heap and frees it once")
{
	Counts counts;
	{
		Function<const void*()> function = Tracked<200>(counts);
		CHECK_FALSE(LivesIn(function, function));
		CHECK(counts.Constructed - counts.Destroyed == 1);

		Function<const void*()> moved = std::move(function);
		CHECK_FALSE(function);
		CHECK(counts.Constructed - counts.Destroyed == 1);
		CHECK(moved() != nullptr);
	}

	CHECK(counts.Constructed == counts.Destroyed);
}

TEST_CASE("A Function with an allocator puts a large callable through it and frees it there once")
{
	CountingAllocator::Reset();

	{
		Function<int(), CountingAllocator> function([padding = std::array<std::byte, 128>{}, value = 7]() {
			(void)padding;

			return value;
		});

		CHECK(CountingAllocator::sAllocations == 1);
		CHECK(function() == 7);

		Function<int(), CountingAllocator> moved = std::move(function);
		CHECK(CountingAllocator::sAllocations == 1);
		CHECK(moved() == 7);
	}

	CHECK(CountingAllocator::sFrees == 1);

	Function<int(), CountingAllocator> small([]() { return 3; });
	CHECK(CountingAllocator::sAllocations == 1);
	CHECK(small() == 3);
}

TEST_CASE("Function moves an inline callable and leaves the source empty")
{
	Counts counts;
	{
		Function<const void*()> source = Tracked<8>(counts);
		Function<const void*()> destination = std::move(source);

		CHECK_FALSE(source);
		CHECK(destination);
		CHECK(LivesIn(destination, destination));
		CHECK(counts.Constructed - counts.Destroyed == 1);
	}

	CHECK(counts.Constructed == counts.Destroyed);
}

TEST_CASE("Move assignment destroys what the target held")
{
	Counts first_counts;
	Counts second_counts;
	{
		Function<const void*()> target = Tracked<8>(first_counts);
		Function<const void*()> source = Tracked<200>(second_counts);
		target = std::move(source);

		CHECK(first_counts.Constructed == first_counts.Destroyed);
		CHECK(second_counts.Constructed - second_counts.Destroyed == 1);
		CHECK_FALSE(source);

		Function<const void*()>& same = target;
		target = std::move(same);
		CHECK(target);
	}

	CHECK(second_counts.Constructed == second_counts.Destroyed);
}

TEST_CASE("Function holds a move-only capture")
{
	auto value = MakeUnique<int>(11);
	Function<int()> function = [captured = std::move(value)] {
		return *captured;
	};
	CHECK(function() == 11);

	Function<int()> moved = std::move(function);
	CHECK(moved() == 11);
}

TEST_CASE("Function honours an over-aligned callable")
{
	Function<int()> function = OverAligned();
	CHECK(function() == 7);

	Function<int()> moved = std::move(function);
	CHECK(moved() == 7);
}

TEST_CASE("Function holds a callable that is not nothrow movable on the heap")
{
	struct ThrowingMove
	{
		ThrowingMove() = default;
		ThrowingMove(const ThrowingMove&) = default;

		ThrowingMove(ThrowingMove&&) noexcept(false) {}

		int operator()() const
		{
			return 9;
		}
	};

	Function<int()> function = ThrowingMove();
	Function<int()> moved = std::move(function);
	CHECK(moved() == 9);
}

TEST_CASE("FunctionRef calls a lambda, a free function, a Function and a function pointer")
{
	int total = 0;
	auto add = [&](int value) {
		total += value;
	};
	FunctionRef<void(int)> from_lambda = add;
	from_lambda(4);
	CHECK(total == 4);

	FunctionRef<int(int)> from_function = Twice;
	CHECK(from_function(8) == 16);

	int (*pointer)(int) = &Twice;
	FunctionRef<int(int)> from_pointer = pointer;
	CHECK(from_pointer(5) == 10);

	Function<int(int)> owning = [](int value) {
		return value + 1;
	};
	FunctionRef<int(int)> from_owning = owning;
	CHECK(from_owning(1) == 2);

	FunctionRef<int(int)> copy = from_owning;
	CHECK(copy(2) == 3);
}

TEST_CASE("FunctionRef views the callable itself and not a copy")
{
	int calls = 0;
	auto lambda = [&calls, state = 0]() mutable {
		return ++state + calls++;
	};
	FunctionRef<int()> view = lambda;
	CHECK(view() == 1);
	CHECK(view() == 3);
}

TEST_CASE("FunctionRef accepts a temporary for the length of a call")
{
	auto call = [](FunctionRef<int(int)> function) {
		return function(10);
	};
	CHECK(call([](int value) { return value + 1; }) == 11);
	CHECK(call(Twice) == 20);
}

TEST_CASE("An empty FunctionRef is false")
{
	CHECK_FALSE(FunctionRef<void()>());
	CHECK_FALSE(FunctionRef<void()>(nullptr));

	int (*null_pointer)() = nullptr;
	CHECK_FALSE(FunctionRef<int()>(null_pointer));
}

#if CR_ASSERTS
TEST_CASE("Calling an empty Function or FunctionRef asserts")
{
	CHECK(Asserts("Called an empty Function", [] { Function<void()>()(); }));
	CHECK(Asserts("Called an empty FunctionRef", [] { FunctionRef<void()>()(); }));
	CHECK_FALSE(Asserts("Called an empty Function", [] { Function<void()>([] {})(); }));
}
#endif

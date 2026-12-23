// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Memory/FixedAllocator.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/InlineAllocator.hpp>
#include <Shared/CountingAllocator.hpp>
#include <Shared/DeathTest.hpp>

#include <string>

namespace {

using namespace CR;

int gLiveTracked = 0;

struct Tracked
{
	int Value = 0;

	Tracked()
	{
		++gLiveTracked;
	}

	Tracked(int value) : Value(value)
	{
		++gLiveTracked;
	}

	Tracked(const Tracked& other) : Value(other.Value)
	{
		++gLiveTracked;
	}

	Tracked(Tracked&& other) noexcept : Value(other.Value)
	{
		other.Value = -1;
		++gLiveTracked;
	}

	Tracked& operator=(const Tracked& other) = default;

	Tracked& operator=(Tracked&& other) noexcept
	{
		Value = other.Value;
		other.Value = -1;

		return *this;
	}

	~Tracked()
	{
		--gLiveTracked;
	}

	bool operator==(const Tracked& other) const
	{
		return Value == other.Value;
	}
};

struct alignas(64) Wide
{
	float32 Values[16] = {};
};

template <typename A>
bool IsInsideObject(const A& array)
{
	const std::byte* data = reinterpret_cast<const std::byte*>(array.Data());
	const std::byte* object = reinterpret_cast<const std::byte*>(&array);

	return data >= object && data < object + sizeof(array);
}

template <typename T, typename A>
Array<int> Values(const Array<T, A>& array)
{
	Array<int> values;

	for (const T& element : array)
	{
		values.PushBack(element.Value);
	}

	return values;
}

} // namespace

static_assert(CR_ASSERTS == !std::is_pointer_v<Array<int>::Iterator>, "Assert builds check iterators");

TEST_CASE("Array grows as elements are pushed")
{
	Array<int> array;
	CHECK(array.IsEmpty());
	CHECK(array.Capacity() == 0);

	for (int index = 0; index < 1000; ++index)
	{
		array.PushBack(index);
	}

	REQUIRE(array.Size() == 1000);
	CHECK(array.Capacity() >= 1000);
	CHECK(array.Front() == 0);
	CHECK(array.Back() == 999);

	int expected = 0;

	for (int value : array)
	{
		CHECK(value == expected++);
	}
}

TEST_CASE("Array inserts and erases in the middle and keeps order")
{
	Array<int> array = {0, 1, 2, 3, 4};

	array.Insert(2, 10);
	CHECK(array == Array<int>{0, 1, 10, 2, 3, 4});

	array.Insert(0, -1);
	array.Insert(array.Size(), 99);
	CHECK(array == Array<int>{-1, 0, 1, 10, 2, 3, 4, 99});

	array.EraseAt(3);
	CHECK(array == Array<int>{-1, 0, 1, 2, 3, 4, 99});

	array.EraseAt(1, 3);
	CHECK(array == Array<int>{-1, 3, 4, 99});

	array.EraseAtSwapBack(0);
	CHECK(array == Array<int>{99, 3, 4});

	CHECK(array.Remove(3));
	CHECK_FALSE(array.Remove(3));
	CHECK(array == Array<int>{99, 4});

	array.PopBack();
	CHECK(array == Array<int>{99});
}

TEST_CASE("Array RemoveIf removes matches and keeps order")
{
	Array<int> array = {1, 2, 3, 4, 5, 6, 7};
	const size_t removed = array.RemoveIf([](int value) { return value % 2 == 0; });

	CHECK(removed == 3);
	CHECK(array == Array<int>{1, 3, 5, 7});
	CHECK(array.Contains(5));
	CHECK(array.IndexOf(7) == 3);
	CHECK(array.IndexOf(2) == kInvalidIndex);
}

TEST_CASE("Array constructs and destroys every non-trivial element exactly once")
{
	gLiveTracked = 0;

	{
		Array<Tracked> array;

		for (int index = 0; index < 100; ++index)
		{
			array.EmplaceBack(index);
		}

		array.Insert(50, Tracked(-5));
		array.EraseAt(10, 20);
		array.Resize(200);
		array.Resize(40);
		array.Refit();

		Array<Tracked> copy = array;
		Array<Tracked> moved = std::move(copy);
		CHECK(copy.IsEmpty());
		CHECK(moved == array);
		CHECK(gLiveTracked == 80);
	}

	CHECK(gLiveTracked == 0);
}

TEST_CASE("Array moves steal heap buffers and copies duplicate them")
{
	Array<int> source = {1, 2, 3};
	const int* buffer = source.Data();

	Array<int> moved = std::move(source);
	CHECK(moved.Data() == buffer);
	CHECK(source.IsEmpty());

	Array<int> copy = moved;
	CHECK(copy.Data() != moved.Data());
	CHECK(copy == moved);

	source = std::move(copy);
	CHECK(source == Array<int>{1, 2, 3});
	CHECK(copy.IsEmpty());
}

TEST_CASE("Array with an inline allocator stays inline up to N and spills past it")
{
	gLiveTracked = 0;

	{
		Array<Tracked, InlineAllocator<4>> array;
		CHECK(array.Capacity() == 4);

		for (int index = 0; index < 4; ++index)
		{
			array.EmplaceBack(index);
		}

		CHECK(IsInsideObject(array));

		array.EmplaceBack(4);
		CHECK_FALSE(IsInsideObject(array));
		CHECK(Values(array) == Array<int>{0, 1, 2, 3, 4});

		Array<Tracked, InlineAllocator<4>> moved = std::move(array);
		CHECK(Values(moved) == Array<int>{0, 1, 2, 3, 4});
		CHECK(array.IsEmpty());

		moved.Resize(3);
		moved.Refit();
		CHECK(IsInsideObject(moved));
		CHECK(Values(moved) == Array<int>{0, 1, 2});

		Array<Tracked, InlineAllocator<4>> inline_moved = std::move(moved);
		CHECK(IsInsideObject(inline_moved));
		CHECK(Values(inline_moved) == Array<int>{0, 1, 2});
		CHECK(gLiveTracked == 3);
	}

	CHECK(gLiveTracked == 0);
}

TEST_CASE("Array keeps over-aligned elements aligned")
{
	Array<Wide> array;

	for (int index = 0; index < 33; ++index)
	{
		array.EmplaceBack();
		CHECK(IsAligned(array.Data(), alignof(Wide)));
	}

	Array<Wide, InlineAllocator<2>> small;
	small.EmplaceBack();
	CHECK(IsAligned(small.Data(), alignof(Wide)));
}

TEST_CASE("Array pushing one of its own elements survives reallocation")
{
	Array<std::string> array = {"first", "second"};
	array.Refit();
	REQUIRE(array.Size() == array.Capacity());

	array.PushBack(array[0]);
	array.Insert(0, array[2]);

	CHECK(array[0] == "first");
	CHECK(array[3] == "first");
	CHECK(array.Size() == 4);
}

TEST_CASE("Array appending or filling from its own elements survives reallocation")
{
	Array<std::string> array = {"first", "second"};
	array.Refit();
	REQUIRE(array.Size() == array.Capacity());

	array.Concat(array.Data(), array.Size());
	CHECK(array == Array<std::string>{"first", "second", "first", "second"});

	array.Refit();
	array.Concat(array);
	CHECK(array.Size() == 8);
	CHECK(array[7] == "second");

	array.Refit();
	array.Resize(12, array[1]);
	CHECK(array.Size() == 12);
	CHECK(array[11] == "second");
}

TEST_CASE("Array inserts and appends grow the capacity geometrically")
{
	Array<int> inserted;

	for (int value = 0; value < 64; ++value)
	{
		inserted.Insert(0, value);
	}

	CHECK(inserted.Size() == 64);
	CHECK(inserted.Capacity() <= 128);
	CHECK(inserted.Front() == 63);
	CHECK(inserted.Back() == 0);

	Array<int> appended;
	appended.Resize(100);
	appended.Refit();

	const int one = 1;
	appended.Concat(&one, 1);
	CHECK(appended.Capacity() >= 200);
}

TEST_CASE("Array resizes with zeroed, filled and uninitialized elements")
{
	Array<uint32> array;
	array.Resize(8);
	CHECK(array.Size() == 8);

	for (uint32 value : array)
	{
		CHECK(value == 0);
	}

	array.Resize(12, 7u);
	CHECK(array[11] == 7);

	array.ResizeUninitialized(20);
	CHECK(array.Size() == 20);

	array.Clear();
	CHECK(array.IsEmpty());
	CHECK(array.Capacity() >= 20);
}

TEST_CASE("Array returns its memory to its allocator")
{
	CountingAllocator::Reset();

	{
		Array<int, CountingAllocator> array;

		for (int index = 0; index < 5000; ++index)
		{
			array.PushBack(index);
		}

		CHECK(CountingAllocator::sAllocations > 0);

		Array<int, CountingAllocator> copy = array;
		CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees + 2);
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("ReleaseBuffer hands over a heap buffer and keeps inline elements")
{
	Array<uint32> values = {1, 2, 3};
	const uint32* data = values.Data();

	uint32* released = values.ReleaseBuffer();
	CHECK(released == data);
	CHECK(values.Size() == 0);
	CHECK(values.Data() == nullptr);
	CHECK(released[2] == 3);
	DynamicAllocator().Free(released);

	Array<uint32, InlineAllocator<4>> inline_values = {1, 2, 3};
	CHECK(inline_values.ReleaseBuffer() == nullptr);
	CHECK(inline_values.Size() == 3);
	CHECK(inline_values[2] == 3);

	Array<uint32, InlineAllocator<2>> spilled = {1, 2, 3};
	const uint32* spilled_data = spilled.Data();

	uint32* spilled_released = spilled.ReleaseBuffer();
	CHECK(spilled_released == spilled_data);
	CHECK(spilled.Size() == 0);
	DynamicAllocator().Free(spilled_released);
}

TEST_CASE("An Array on a FixedAllocator fills to N and refits without moving")
{
	Array<int, FixedAllocator<8>> values = {1, 2};
	const int* data = values.Data();

	values.Refit();
	CHECK(values.Data() == data);
	CHECK(values.Capacity() == 8);

	for (int value = 3; value <= 8; ++value)
	{
		values.PushBack(value);
	}

	CHECK(values.Size() == 8);
	CHECK(values.Data() == data);
	CHECK(values[7] == 8);

	values.Clear();
	values.Refit();
	CHECK(values.Capacity() == 8);
}

TEST_CASE("Array iterators go stale when the array changes in a way that can move elements")
{
	Array<int> array = {1, 2, 3};
	Array<int>::Iterator it = array.begin();

	array[0] = 10;
	CHECK(*it == 10);

#if CR_ASSERTS
	CHECK_FALSE(it.IsStale());

	array.PushBack(4);
	CHECK(it.IsStale());

	it = array.begin();
	array.EraseAt(0);
	CHECK(it.IsStale());

	it = array.begin();
	array.Reserve(1000);
	CHECK(it.IsStale());

	it = array.begin();
	array.Reserve(1);
	CHECK_FALSE(it.IsStale());
#endif
}

#if CR_ASSERTS
TEST_CASE("Array asserts on every access past the end and a valid access does not")
{
	Array<int> array = {1, 2, 3};

	for (size_t index = 0; index < 5; ++index)
	{
		CHECK(Asserts("Array index out of range", [&] { array[index] = 0; }) == (index >= 3));
	}

	CHECK(Asserts("Array index out of range", [] { (void)(Array<int>().Front()); }));
	CHECK(Asserts("Back of an empty array", [] { (void)(Array<int>().Back()); }));
	CHECK(Asserts("PopBack on an empty array", [] { Array<int>().PopBack(); }));
	CHECK(Asserts("Array insert position out of range", [&] { array.Insert(4, 9); }));
	CHECK_FALSE(Asserts("Array insert position out of range", [&] { array.Insert(3, 9); }));
	CHECK(Asserts("Array erase range out of range", [&] { array.EraseAt(2, 2); }));
	CHECK_FALSE(Asserts("Array erase range out of range", [&] { array.EraseAt(2, 1); }));
	CHECK(Asserts("Array index out of range", [&] { array.EraseAtSwapBack(3); }));
	CHECK(Asserts("Array iterator out of range", [&] { (void)(*array.end()); }));
}

TEST_CASE("Array asserts when an iterator is used after the array changed")
{
	Array<int> array = {1, 2, 3};

	CHECK(Asserts("Array iterator used after the array changed", [&] {
		Array<int>::Iterator it = array.begin();
		array.PushBack(4);
		(void)(*it);
	}));
	CHECK(Asserts("Array iterator used after the array changed", [&] {
		Array<int>::Iterator it = array.begin();
		array.EraseAt(0);
		(void)(*it);
	}));
	CHECK_FALSE(Asserts("Array iterator used after the array changed", [&] {
		Array<int>::Iterator it = array.begin();
		array[0] = 10;
		(void)(*it);
	}));
}

TEST_CASE("An Array on a FixedAllocator asserts past N and not at N")
{
	CHECK(Asserts("Fixed storage asked for more than it holds", [] {
		Array<int, FixedAllocator<4>> values = {1, 2, 3, 4};
		values.PushBack(5);
	}));
	CHECK_FALSE(Asserts("Fixed storage asked for more than it holds", [] {
		Array<int, FixedAllocator<4>> values = {1, 2, 3};
		values.PushBack(4);
		values.Refit();
	}));
}

TEST_CASE("Asserts counts only the assert it names")
{
	Array<int> empty;

	CHECK_FALSE(Asserts("Back of an empty array", [&] { (void)empty.Front(); }));
	CHECK(Asserts("Array index out of range", [&] { (void)empty.Front(); }));
}
#endif

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Algorithms.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Shared/DeathTest.hpp>

namespace {

using namespace CR;

constexpr int SumOf(Span<const int> values)
{
	int sum = 0;

	for (int value : values)
	{
		sum += value;
	}

	return sum;
}

constexpr int kValues[] = {1, 2, 3, 4};

static_assert(SumOf(kValues) == 10);
static_assert(Span<const int>(kValues).Slice(1, 2).Size() == 2);

} // namespace

TEST_CASE("Span views C arrays and Arrays")
{
	int raw[] = {1, 2, 3};
	Array<int> array = {7, 8, 9, 10};

	CHECK(SumOf(raw) == 6);
	CHECK(SumOf(array) == 34);

	Span<int> writable = array;
	writable[0] = 70;
	CHECK(array[0] == 70);

	Span<const int> read_only = writable;
	CHECK(read_only.Data() == array.Data());
	CHECK(read_only.Size() == 4);

	const Array<int>& const_array = array;
	Span<const int> from_const = const_array;
	CHECK(from_const.Back() == 10);

	Span deduced = array;
	CHECK(deduced.Size() == 4);
}

TEST_CASE("Span takes a pointer and a literal zero count")
{
	int values[3] = {1, 2, 3};

	const Span<int> empty(values, 0);
	CHECK(empty.Size() == 0);

	const Span<int> none(nullptr, 0);
	CHECK(none.Size() == 0);

	const Span<int> range(values, values + 3);
	CHECK(range.Size() == 3);
}

TEST_CASE("Span slices with Slice, First and Last")
{
	Array<int> array = {0, 1, 2, 3, 4, 5};
	Span<const int> span = array;

	CHECK(span.Slice(2).ContentEquals(Span<const int>(array.Data() + 2, 4)));
	CHECK(span.Slice(2, 2).Front() == 2);
	CHECK(span.Slice(4, 100).Size() == 2);
	CHECK(span.Slice(6).IsEmpty());
	CHECK(span.First(2).Back() == 1);
	CHECK(span.Last(2).Front() == 4);
	CHECK(span.IndexOf(3) == 3);
	CHECK_FALSE(span.Contains(9));
}

TEST_CASE("Span compares contents only when asked")
{
	int left[] = {1, 2, 3};
	int right[] = {1, 2, 3};

	CHECK(Span<int>(left).ContentEquals(Span<int>(right)));
	CHECK(Span<int>(left).Data() != Span<int>(right).Data());
	CHECK_FALSE(Span<int>(left).First(2).ContentEquals(Span<int>(right)));
}

TEST_CASE("Span works with the algorithms and as bytes")
{
	int values[] = {5, 1, 4};
	Span<int> span = values;

	Sort(span);
	CHECK(values[0] == 1);
	CHECK(values[2] == 5);
	CHECK(BinarySearch(span, 4) == 1);

	Span<const std::byte> bytes = span.ToByteView();
	CHECK(bytes.Size() == sizeof(values));

	Span<std::byte> writable_bytes = span.ToByteView();
	writable_bytes[0] = std::byte{0};
	CHECK((values[0] & 0xFF) == 0);
}

namespace {

struct DigestHolder
{
	uint8 Bytes[32];
	uint32 Value;
};

static_assert(requires(uint8 (&bytes)[32]) {
	{ ToByteView(bytes) } -> std::same_as<ByteView>;
});
static_assert(requires(const uint8 (&bytes)[32]) {
	{ ToByteView(bytes) } -> std::same_as<ConstByteView>;
});
static_assert(requires(uint32* pointer) {
	{ ToByteView(pointer) } -> std::same_as<ByteView>;
});
static_assert(requires(const uint32* pointer) {
	{ ToByteView(pointer) } -> std::same_as<ConstByteView>;
});
static_assert(!IsPointerArgument<uint8 (&)[32]>);
static_assert(!IsPointerArgument<const char (&)[4]>);

} // namespace

TEST_CASE("ToByteView views a whole C array and never decays it to one element")
{
	DigestHolder holder = {};
	const DigestHolder& read_only = holder;

	ByteView bytes = ToByteView(holder.Bytes);
	CHECK(bytes.Data() == reinterpret_cast<std::byte*>(holder.Bytes));
	CHECK(bytes.Size() == 32);

	bytes[31] = std::byte{9};
	CHECK(holder.Bytes[31] == 9);

	ConstByteView const_bytes = ToByteView(read_only.Bytes);
	CHECK(const_bytes.Size() == 32);

	CHECK(ToByteView("abc").Size() == 4);

	uint16 wide[3] = {};
	CHECK(ToByteView(wide).Size() == 6);
}

TEST_CASE("ToByteView of a pointer views the one object it points to")
{
	DigestHolder holder = {};
	const DigestHolder* read_only = &holder;

	CHECK(ToByteView(&holder.Value).Size() == sizeof(uint32));
	CHECK(ToByteView(&holder.Bytes).Size() == 32);
	CHECK(ToByteView(read_only).Size() == sizeof(DigestHolder));

	uint8* first = &holder.Bytes[0];
	CHECK(ToByteView(first).Size() == 1);
}

#if CR_ASSERTS
TEST_CASE("Span asserts on every access past the end and a valid access does not")
{
	int values[] = {1, 2, 3};
	const Span<int> span(values);

	for (size_t index = 0; index < 5; ++index)
	{
		CHECK(Asserts("Span index out of range", [&] { span[index] = 0; }) == (index >= 3));
	}

	CHECK(Asserts("Span index out of range", [] { (void)(Span<int>().Front()); }));
	CHECK(Asserts("Back of an empty span", [] { (void)(Span<int>().Back()); }));
	CHECK(Asserts("Slice starts past the end", [&] { (void)span.Slice(4); }));
	CHECK_FALSE(Asserts("Slice starts past the end", [&] { (void)span.Slice(3); }));
	CHECK(Asserts("Span has fewer elements than asked for", [&] { (void)span.First(4); }));
	CHECK(Asserts("Span has fewer elements than asked for", [&] { (void)span.Last(4); }));
	CHECK_FALSE(Asserts("Span has fewer elements than asked for", [&] { (void)span.Last(3); }));
	CHECK(Asserts("Span range ends before it starts", [&] { (void)(Span<int>(values + 2, values + 1)); }));
}
#endif

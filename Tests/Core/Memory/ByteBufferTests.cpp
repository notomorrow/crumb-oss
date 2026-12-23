// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Bits.hpp>
#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/DynamicAllocator.hpp>
#include <Core/Memory/FixedAllocator.hpp>
#include <Core/Memory/InlineAllocator.hpp>
#include <Shared/CountingAllocator.hpp>
#include <Shared/DeathTest.hpp>

#include <cstddef>
#include <limits>
#include <type_traits>

namespace {

using namespace CR;

using CountingByteBuffer = BasicByteBuffer<CountingAllocator>;


using InlineByteBuffer = BasicByteBuffer<InlineAllocator<2, CountingAllocator>>;

[[maybe_unused]] inline constexpr size_t kMaxSize = std::numeric_limits<size_t>::max();


struct MisalignedAllocator
{
	template <typename T>
	using Allocation = DynamicAllocation<T>;

	static constexpr size_t kBoundary = 256;
	static constexpr size_t kOffset = 16;

	void* Allocate(size_t size, size_t alignment)
	{
		std::byte* base = static_cast<std::byte*>(DynamicAllocator().Allocate(size + kBoundary * 2, kBoundary));
		std::byte* pointer = base + (alignment >= kBoundary ? kBoundary : kOffset);
		Memory::Copy(pointer - sizeof(void*), reinterpret_cast<const std::byte*>(&base), sizeof(void*));

		return pointer;
	}

	void Free(void* pointer)
	{
		std::byte* base = nullptr;
		Memory::Copy(
			reinterpret_cast<std::byte*>(&base),
			static_cast<const std::byte*>(pointer) - sizeof(void*),
			sizeof(void*));
		DynamicAllocator().Free(base);
	}
};

struct alignas(16) Vertex
{
	float32 Position[3];
	uint32 Color;
};

static_assert(std::is_same_v<ByteView, Span<std::byte>>);
static_assert(std::is_same_v<ConstByteView, Span<const std::byte>>);
static_assert(!std::is_copy_constructible_v<ByteBuffer>);
static_assert(!std::is_copy_assignable_v<ByteBuffer>);
static_assert(std::is_nothrow_move_constructible_v<ByteBuffer>);
static_assert(std::is_nothrow_move_assignable_v<ByteBuffer>);
static_assert(!std::is_copy_constructible_v<FixedByteBuffer<32>>);
static_assert(!std::is_convertible_v<const ByteBuffer&, BasicByteBuffer<CountingAllocator>>);

bool IsInsideObject(const void* object, size_t object_size, const void* pointer)
{
	const std::byte* begin = static_cast<const std::byte*>(object);
	const std::byte* address = static_cast<const std::byte*>(pointer);

	return address >= begin && address < begin + object_size;
}

bool AllBytesAre(ConstByteView view, std::byte value)
{
	for (std::byte byte : view)
	{
		if (byte != value)
		{
			return false;
		}
	}

	return true;
}

ByteBuffer MakeCountingBytes(size_t count)
{
	ByteBuffer buffer(count, false);

	for (size_t index = 0; index < count; ++index)
	{
		buffer[index] = static_cast<std::byte>(index);
	}

	return buffer;
}

} // namespace

TEST_CASE("An empty ByteBuffer allocates nothing")
{
	CountingAllocator::Reset();

	{
		CountingByteBuffer buffer;

		CHECK(buffer.Size() == 0);
		CHECK(buffer.GetCapacity() == 0);
		CHECK(buffer.Data() == nullptr);
		CHECK(buffer.IsEmpty());
		CHECK_FALSE(buffer.Any());

		CountingByteBuffer sized(0);
		CHECK(sized.Data() == nullptr);
	}

	CHECK(CountingAllocator::sAllocations == 0);
	CHECK(CountingAllocator::sFrees == 0);
}

TEST_CASE("A sized ByteBuffer is zeroed and its capacity rounds up to the alignment")
{
	ByteBuffer buffer(21);

	CHECK(buffer.Size() == 21);
	CHECK(buffer.GetCapacity() == 32);
	CHECK(buffer.Any());
	CHECK(AllBytesAre(buffer.ToByteView(), std::byte{0}));

	BasicByteBuffer<DynamicAllocator, 64> wide(65);
	CHECK(wide.GetCapacity() == 128);

	BasicByteBuffer<DynamicAllocator, 1> narrow(21);
	CHECK(narrow.GetCapacity() == 21);
}

TEST_CASE("A ByteBuffer copies the bytes it is made from")
{
	uint8 source[] = {1, 2, 3, 4, 5};

	ByteBuffer from_pointer(sizeof(source), source);
	source[4] = 9;
	CHECK(from_pointer.Size() == 5);
	CHECK(from_pointer[4] == std::byte{5});
	source[4] = 5;

	ByteBuffer from_view(Span<const uint8>(source).ToByteView());
	CHECK(from_view == from_pointer);

	ByteBuffer from_writable_view(from_pointer.ToByteView());
	CHECK(from_writable_view == from_pointer);
}

TEST_CASE("ByteBuffer data is aligned on the heap and inline")
{
	for (size_t size : {1u, 7u, 16u, 33u, 1000u})
	{
		ByteBuffer buffer(size);
		CHECK(IsAligned(buffer.Data(), 16));

		BasicByteBuffer<DynamicAllocator, 64> wide(size);
		CHECK(IsAligned(wide.Data(), 64));

		BasicByteBuffer<InlineAllocator<2, DynamicAllocator>, 64> inline_wide(size);
		CHECK(IsAligned(inline_wide.Data(), 64));
	}

	FixedByteBuffer<24> fixed(24);
	CHECK(IsAligned(fixed.Data(), 16));
}

TEST_CASE("FixedByteBuffer holds exactly N bytes inside itself")
{
	FixedByteBuffer<20> buffer;

	CHECK(buffer.GetCapacity() == 20);
	CHECK(buffer.Size() == 0);
	CHECK(IsAligned(buffer.Data(), 16));
	CHECK(sizeof(buffer) <= 48);

	buffer.SetSize(20);
	CHECK(buffer.GetCapacity() == 20);
	CHECK(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));
	CHECK(AllBytesAre(buffer.ToByteView(), std::byte{0}));

	buffer.Fill(20, 0, std::byte{7});
	buffer.SetCapacity(8);
	CHECK(buffer.Size() == 8);
	CHECK(buffer.GetCapacity() == 20);
	CHECK(AllBytesAre(buffer.ToByteView(), std::byte{7}));

	buffer.Clear();
	CHECK(buffer.Size() == 0);
	CHECK(buffer.GetCapacity() == 20);
	CHECK(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));
}

TEST_CASE("A ByteBuffer on an InlineAllocator keeps its bytes inside itself until they outgrow it")
{
	BasicByteBuffer<InlineAllocator<4>> buffer;

	CHECK(buffer.GetCapacity() == 64);

	buffer.SetSize(40);
	CHECK(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));

	buffer.Fill(40, 0, std::byte{7});
	buffer.SetSize(100);

	CHECK_FALSE(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));
	CHECK(buffer.GetCapacity() == 112);
	CHECK(AllBytesAre(buffer.ToByteView(0, 40), std::byte{7}));
	CHECK(AllBytesAre(buffer.ToByteView(40), std::byte{0}));

	buffer.Clear();
	CHECK(buffer.Size() == 0);
	CHECK(buffer.GetCapacity() == 64);
	CHECK(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));
}

TEST_CASE("SetSize zeroes only the bytes it adds and keeps the capacity when shrinking")
{
	ByteBuffer buffer(8, false);
	buffer.Fill(8, 0, std::byte{0xAB});

	buffer.SetSize(12);
	CHECK(AllBytesAre(buffer.ToByteView(0, 8), std::byte{0xAB}));
	CHECK(AllBytesAre(buffer.ToByteView(8), std::byte{0}));

	buffer.Fill(12, 0, std::byte{0xCD});
	buffer.SetSize(4);
	CHECK(buffer.Size() == 4);
	CHECK(buffer.GetCapacity() == 16);

	buffer.SetSize(12, false);
	CHECK(AllBytesAre(buffer.ToByteView(), std::byte{0xCD}));

	buffer.SetSize(4);
	buffer.SetSize(12);
	CHECK(AllBytesAre(buffer.ToByteView(0, 4), std::byte{0xCD}));
	CHECK(AllBytesAre(buffer.ToByteView(4), std::byte{0}));
}

TEST_CASE("SetCapacity keeps the bytes that fit and frees at zero")
{
	CountingAllocator::Reset();

	{
		CountingByteBuffer buffer(20, false);
		buffer.Fill(20, 0, std::byte{3});
		CHECK(buffer.GetCapacity() == 32);
		CHECK(CountingAllocator::sAllocations == 1);

		buffer.SetCapacity(30);
		CHECK(CountingAllocator::sAllocations == 1);

		buffer.SetCapacity(100);
		CHECK(CountingAllocator::sAllocations == 2);
		CHECK(buffer.GetCapacity() == 112);
		CHECK(buffer.Size() == 20);
		CHECK(AllBytesAre(buffer.ToByteView(), std::byte{3}));

		buffer.SetCapacity(10);
		CHECK(buffer.GetCapacity() == 16);
		CHECK(buffer.Size() == 10);
		CHECK(AllBytesAre(buffer.ToByteView(), std::byte{3}));

		buffer.SetCapacity(0);
		CHECK(buffer.GetCapacity() == 0);
		CHECK(buffer.Size() == 0);
		CHECK(buffer.Data() == nullptr);
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("SetCapacity on inline storage keeps the bytes")
{
	CountingAllocator::Reset();

	{
		InlineByteBuffer buffer(20, false);
		buffer.Fill(20, 0, std::byte{9});

		buffer.SetCapacity(200);
		CHECK(buffer.GetCapacity() == 208);
		CHECK(AllBytesAre(buffer.ToByteView(), std::byte{9}));

		buffer.SetCapacity(16);
		CHECK(buffer.GetCapacity() == 32);
		CHECK(buffer.Size() == 16);
		CHECK(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));
		CHECK(AllBytesAre(buffer.ToByteView(), std::byte{9}));
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("SetCapacity within inline storage that holds it allocates nothing")
{
	CountingAllocator::Reset();

	{
		InlineByteBuffer buffer(20, false);
		buffer.Fill(20, 0, std::byte{4});

		buffer.SetCapacity(16);
		buffer.SetCapacity(32);
		buffer.SetCapacity(0);

		CHECK(buffer.GetCapacity() == 32);
		CHECK(buffer.Size() == 0);
		CHECK(IsInsideObject(&buffer, sizeof(buffer), buffer.Data()));
	}

	CHECK(CountingAllocator::sAllocations == 0);
	CHECK(CountingAllocator::sFrees == 0);
}

TEST_CASE("SetCapacity that rounds to the current capacity still cuts the size")
{
	ByteBuffer buffer(32);

	buffer.SetCapacity(30);
	CHECK(buffer.GetCapacity() == 32);
	CHECK(buffer.Size() == 30);
}

TEST_CASE("Write and Fill change only the range they are given")
{
	ByteBuffer buffer(8);
	const uint8 values[] = {1, 2, 3};

	buffer.Write(3, 2, values);
	buffer.Fill(2, 6, std::byte{0xFF});
	buffer.Write(0, 8, nullptr);
	buffer.Fill(0, 8, std::byte{1});

	const uint8 expected[] = {0, 0, 1, 2, 3, 0, 0xFF, 0xFF};
	CHECK(buffer.ToByteView().ContentEquals(Span<const uint8>(expected).ToByteView()));
}

#if CR_ASSERTS
TEST_CASE("Write and Fill assert past the size and a write that fits does not")
{
	ByteBuffer buffer(8);
	const uint8 values[] = {1, 2, 3};

	CHECK(Asserts("ByteBuffer write out of range", [&] { buffer.Write(3, 6, values); }));
	CHECK_FALSE(Asserts("ByteBuffer write out of range", [&] { buffer.Write(3, 5, values); }));
	CHECK(Asserts("ByteBuffer fill out of range", [&] { buffer.Fill(9, 0, std::byte{0}); }));
	CHECK(Asserts("ByteBuffer fill out of range", [&] { buffer.Fill(1, kInvalidIndex, std::byte{0}); }));
	CHECK_FALSE(Asserts("ByteBuffer fill out of range", [&] { buffer.Fill(8, 0, std::byte{0}); }));
	CHECK(Asserts("ByteBuffer index out of range", [&] { (void)buffer[8]; }));
	CHECK(Asserts("ByteBuffer view starts past the end", [&] { (void)buffer.ToByteView(9); }));
	CHECK(Asserts("SetData given bytes from the same buffer", [&] { buffer.SetData(4, buffer.Data() + 2); }));
}

TEST_CASE("Sizes that would overflow assert instead of wrapping")
{
	CHECK(Asserts("ByteBuffer size overflows", [] { ByteBuffer buffer; buffer.SetCapacity(kMaxSize - 3); }));
	CHECK(Asserts("ByteBuffer size overflows", [] { ByteBuffer buffer; buffer.SetSize(kMaxSize - 3); }));
	CHECK(Asserts("ByteBuffer size overflows", [] { ByteBuffer buffer(kMaxSize - 3); }));
	CHECK_FALSE(Asserts("ByteBuffer size overflows", [] { ByteBuffer buffer; buffer.SetCapacity(64); }));

	CHECK(Asserts("ByteBuffer append overflows its size", [] {
		ByteBuffer buffer(10);
		buffer.InsertRaw(buffer.Data(), kMaxSize - 3);
	}));
	CHECK_FALSE(Asserts("ByteBuffer append overflows its size", [] {
		ByteBuffer buffer(10);
		buffer.InsertRaw(buffer.Data(), 10);
	}));
}

TEST_CASE("FixedByteBuffer asserts past N and not at N")
{
	CHECK(Asserts("Fixed storage asked for more than it holds", [] { FixedByteBuffer<20> buffer(21); }));
	CHECK_FALSE(Asserts("Fixed storage asked for more than it holds", [] { FixedByteBuffer<20> buffer(20); }));
	CHECK(Asserts("FixedByteBuffer asked for more bytes than it holds", [] {
		FixedByteBuffer<20> buffer(20);
		buffer.SetSize(21);
	}));
	CHECK(Asserts("FixedByteBuffer asked for more bytes than it holds", [] {
		FixedByteBuffer<20> buffer(16);
		buffer.Insert(uint64{1});
	}));
	CHECK_FALSE(Asserts("FixedByteBuffer asked for more bytes than it holds", [] {
		FixedByteBuffer<20> buffer(16);
		buffer.Insert(uint32{1});
	}));
}
#endif

TEST_CASE("Read copies bytes inside the size and refuses the rest")
{
	ByteBuffer buffer = MakeCountingBytes(8);

	std::byte bytes[4] = {};
	CHECK(buffer.Read(4, 4, bytes));
	CHECK(bytes[0] == std::byte{4});
	CHECK(bytes[3] == std::byte{7});

	std::byte untouched[2] = {std::byte{0x55}, std::byte{0x55}};
	CHECK_FALSE(buffer.Read(7, 2, untouched));
	CHECK_FALSE(buffer.Read(8, 0, untouched));
	CHECK(untouched[0] == std::byte{0x55});

	uint32 value = 0;
	CHECK(buffer.Read(4, &value));
	CHECK(value == 0x07060504u);
	CHECK_FALSE(buffer.Read(5, &value));
	CHECK(value == 0x07060504u);
}

TEST_CASE("ToByteView views the buffer and clamps to its end")
{
	ByteBuffer buffer = MakeCountingBytes(10);

	ByteView whole = buffer.ToByteView();
	CHECK(whole.Data() == buffer.Data());
	CHECK(whole.Size() == 10);

	ByteView tail = buffer.ToByteView(6);
	CHECK(tail.Size() == 4);
	CHECK(tail[0] == std::byte{6});

	CHECK(buffer.ToByteView(6, 100).Size() == 4);
	CHECK(buffer.ToByteView(2, 3).Size() == 3);
	CHECK(buffer.ToByteView(10).IsEmpty());

	tail[0] = std::byte{0x77};
	CHECK(buffer[6] == std::byte{0x77});

	const ByteBuffer& read_only = buffer;
	ConstByteView view = read_only.ToByteView(1, 2);
	CHECK(view[0] == std::byte{1});

	Span<std::byte> span(buffer);
	CHECK(span.Size() == 10);
}

TEST_CASE("Copy makes a separate buffer in any allocator and alignment")
{
	ByteBuffer buffer = MakeCountingBytes(40);

	ByteBuffer same = buffer.Copy();
	CHECK(same == buffer);
	CHECK(same.Data() != buffer.Data());

	CountingAllocator::Reset();

	{
		CountingByteBuffer counted = buffer.Copy<CountingAllocator>();
		CHECK(CountingAllocator::sAllocations == 1);
		CHECK(counted == buffer);
		CHECK(buffer == counted);
	}

	CHECK(CountingAllocator::sFrees == 1);

	FixedByteBuffer<64> fixed = buffer.Copy<FixedAllocator<64, kByteBufferAlignment>>();
	CHECK(fixed == buffer);
	CHECK(IsInsideObject(&fixed, sizeof(fixed), fixed.Data()));

	BasicByteBuffer<DynamicAllocator, 64> wide = fixed.Copy<DynamicAllocator, 64>();
	CHECK(wide == buffer);
	CHECK(IsAligned(wide.Data(), 64));

	same[0] = std::byte{0xEE};
	CHECK(same != buffer);
	CHECK(buffer[0] == std::byte{0});
	CHECK(same.GetHash() != buffer.GetHash());
	CHECK(buffer.Copy().GetHash() == buffer.GetHash());
}

TEST_CASE("Moving a ByteBuffer steals heap storage and copies inline storage")
{
	ByteBuffer source = MakeCountingBytes(48);
	const std::byte* data = source.Data();

	ByteBuffer moved(std::move(source));
	CHECK(moved.Data() == data);
	CHECK(moved.Size() == 48);
	CHECK(moved.GetCapacity() == 48);
	CHECK(source.Size() == 0);
	CHECK(source.GetCapacity() == 0);
	CHECK(source.Data() == nullptr);

	ByteBuffer assigned(4);
	assigned = std::move(moved);
	CHECK(assigned.Data() == data);
	CHECK(moved.Data() == nullptr);

	FixedByteBuffer<32> fixed_source(20, false);
	fixed_source.Fill(20, 0, std::byte{5});

	FixedByteBuffer<32> fixed_moved(std::move(fixed_source));
	CHECK(IsInsideObject(&fixed_moved, sizeof(fixed_moved), fixed_moved.Data()));
	CHECK(fixed_moved.Size() == 20);
	CHECK(AllBytesAre(fixed_moved.ToByteView(), std::byte{5}));
	CHECK(fixed_source.Size() == 0);

	InlineByteBuffer inline_source(20, false);
	inline_source.Fill(20, 0, std::byte{5});

	InlineByteBuffer inline_moved(std::move(inline_source));
	CHECK(IsInsideObject(&inline_moved, sizeof(inline_moved), inline_moved.Data()));
	CHECK(AllBytesAre(inline_moved.ToByteView(), std::byte{5}));
	CHECK(inline_source.Size() == 0);
}

TEST_CASE("Moving a spilled inline ByteBuffer takes its heap block")
{
	CountingAllocator::Reset();

	{
		InlineByteBuffer spilled(100, false);
		spilled.Fill(100, 0, std::byte{6});
		const std::byte* data = spilled.Data();

		InlineByteBuffer moved(std::move(spilled));
		CHECK(moved.Data() == data);
		CHECK(moved.Size() == 100);
		CHECK(moved.GetCapacity() == 112);
		CHECK(AllBytesAre(moved.ToByteView(), std::byte{6}));
		CHECK(spilled.Size() == 0);
		CHECK(spilled.GetCapacity() == 32);
		CHECK(IsInsideObject(&spilled, sizeof(spilled), spilled.Data()));

		InlineByteBuffer assigned(40);
		assigned = std::move(moved);
		CHECK(assigned.Data() == data);
		CHECK(moved.Size() == 0);
		CHECK(CountingAllocator::sAllocations == 2);
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("Insert appends values and grows geometrically")
{
	CountingAllocator::Reset();

	{
		CountingByteBuffer buffer;

		for (uint32 value = 0; value < 4096; ++value)
		{
			buffer.Insert(value);
		}

		CHECK(buffer.Size() == 4096 * sizeof(uint32));
		CHECK(CountingAllocator::sAllocations <= 11);

		uint32 value = 0;
		CHECK(buffer.Read(4095 * sizeof(uint32), &value));
		CHECK(value == 4095);
		CHECK(buffer.Read(17 * sizeof(uint32), &value));
		CHECK(value == 17);
	}

	CHECK(CountingAllocator::sAllocations == CountingAllocator::sFrees);
}

TEST_CASE("InsertRaw appends bytes and may append from the buffer itself")
{
	ByteBuffer buffer;
	const uint8 values[] = {1, 2, 3, 4, 5};

	buffer.InsertRaw(values, sizeof(values));
	buffer.InsertRaw(nullptr, 0);
	CHECK(buffer.Size() == 5);
	CHECK(buffer.GetCapacity() == 16);

	buffer.InsertRaw(buffer.Data(), 5);
	buffer.InsertRaw(buffer.Data(), 10);
	CHECK(buffer.Size() == 20);

	const uint8 expected[] = {1, 2, 3, 4, 5, 1, 2, 3, 4, 5, 1, 2, 3, 4, 5, 1, 2, 3, 4, 5};
	CHECK(buffer.ToByteView().ContentEquals(Span<const uint8>(expected).ToByteView()));

	FixedByteBuffer<20> fixed;
	fixed.InsertRaw(values, 5);
	fixed.InsertRaw(values, 5);
	fixed.InsertRaw(fixed.Data(), 10);
	CHECK(fixed.Size() == 20);
	CHECK(IsInsideObject(&fixed, sizeof(fixed), fixed.Data()));
	CHECK(fixed.ToByteView().ContentEquals(Span<const uint8>(expected).ToByteView()));

	BasicByteBuffer<InlineAllocator<1>> spilling;
	spilling.InsertRaw(values, 5);
	spilling.InsertRaw(values, 5);
	CHECK(IsInsideObject(&spilling, sizeof(spilling), spilling.Data()));

	spilling.InsertRaw(spilling.Data(), 10);
	CHECK(spilling.Size() == 20);
	CHECK_FALSE(IsInsideObject(&spilling, sizeof(spilling), spilling.Data()));
	CHECK(spilling.ToByteView().ContentEquals(Span<const uint8>(expected).ToByteView()));
}

TEST_CASE("A ByteBuffer takes over an array's heap buffer without copying")
{
	Array<Vertex> vertices(10);
	vertices[9].Color = 0xAABBCCDD;
	const void* data = vertices.Data();
	const size_t capacity = vertices.Capacity() * sizeof(Vertex);

	ByteBuffer buffer(std::move(vertices));
	CHECK(static_cast<const void*>(buffer.Data()) == data);
	CHECK(buffer.Size() == 10 * sizeof(Vertex));
	CHECK(buffer.GetCapacity() == capacity);
	CHECK(vertices.Size() == 0);
	CHECK(vertices.Data() == nullptr);

	Vertex last = {};
	CHECK(buffer.Read(9 * sizeof(Vertex), &last));
	CHECK(last.Color == 0xAABBCCDD);

	buffer.Insert(uint32{1});
	CHECK(buffer.Size() == 10 * sizeof(Vertex) + 4);

	Array<uint32> indices = {1, 2, 3, 4, 5, 6, 7, 8};
	const void* index_data = indices.Data();

	buffer = std::move(indices);
	CHECK(static_cast<const void*>(buffer.Data()) == index_data);
	CHECK(buffer.Size() == 32);
	CHECK(indices.Size() == 0);
}

TEST_CASE("Taking over an array frees its buffer once and allocates nothing")
{
	CountingAllocator::Reset();

	{
		Array<uint32, CountingAllocator> values(64);
		values[63] = 63;
		CHECK(CountingAllocator::sAllocations == 1);

		CountingByteBuffer buffer(std::move(values));
		CHECK(CountingAllocator::sAllocations == 1);
		CHECK(CountingAllocator::sFrees == 0);
		CHECK(buffer.Size() == 64 * sizeof(uint32));
	}

	CHECK(CountingAllocator::sAllocations == 1);
	CHECK(CountingAllocator::sFrees == 1);
}

TEST_CASE("Taking over an inline or less aligned array copies its bytes")
{
	Array<uint32, InlineAllocator<4>> inline_values = {1, 2, 3};

	BasicByteBuffer<InlineAllocator<4>> inline_bytes(std::move(inline_values));
	CHECK(inline_bytes.Size() == 12);
	CHECK(IsInsideObject(&inline_bytes, sizeof(inline_bytes), inline_bytes.Data()));
	CHECK(inline_values.Size() == 0);

	uint32 value = 0;
	CHECK(inline_bytes.Read(8, &value));
	CHECK(value == 3);

	Array<uint32, MisalignedAllocator> values = {1, 2, 3, 4, 5, 6, 7, 8};
	const void* data = values.Data();
	REQUIRE_FALSE(IsAligned(data, 256));

	BasicByteBuffer<MisalignedAllocator, 256> wide(std::move(values));
	CHECK(wide.Size() == 32);
	CHECK(IsAligned(wide.Data(), 256));
	CHECK(static_cast<const void*>(wide.Data()) != data);
	CHECK(values.Size() == 0);
	CHECK(values.Data() == nullptr);

	uint32 last = 0;
	CHECK(wide.Read(28, &last));
	CHECK(last == 8);
}

TEST_CASE("Taking over a spilled inline array takes its heap buffer")
{
	Array<uint32, InlineAllocator<1>> values = {1, 2, 3, 4, 5, 6, 7, 8};
	const void* data = values.Data();
	REQUIRE(IsAligned(data, kByteBufferAlignment));

	BasicByteBuffer<InlineAllocator<1>> bytes(std::move(values));
	CHECK(static_cast<const void*>(bytes.Data()) == data);
	CHECK(bytes.Size() == 32);
	CHECK(values.Size() == 0);
}

TEST_CASE("SetData replaces the contents and Clear frees them")
{
	CountingAllocator::Reset();

	{
		CountingByteBuffer buffer(64);
		const uint8 values[] = {9, 8, 7};

		buffer.SetData(sizeof(values), values);
		CHECK(buffer.Size() == 3);
		CHECK(buffer.GetCapacity() == 16);
		CHECK(buffer[0] == std::byte{9});

		buffer.Clear();
		CHECK(buffer.Size() == 0);
		CHECK(buffer.GetCapacity() == 0);
		CHECK(buffer.Data() == nullptr);
	}

	CHECK(CountingAllocator::sAllocations == 2);
	CHECK(CountingAllocator::sFrees == 2);
}

TEST_CASE("The array a FixedByteBuffer returns refits in place")
{
	FixedByteBuffer<16> buffer(6);
	Array<std::byte, FixedAllocator<16, kByteBufferAlignment>> bytes = buffer.ToArray();

	bytes.Refit();
	CHECK(bytes.Size() == 6);
	CHECK(bytes.Capacity() == 16);
}

TEST_CASE("ToArray copies the bytes into an array")
{
	ByteBuffer buffer = MakeCountingBytes(6);
	Array<std::byte> bytes = buffer.ToArray();

	CHECK(bytes.Size() == 6);
	CHECK(static_cast<const void*>(bytes.Data()) != static_cast<const void*>(buffer.Data()));
	CHECK(bytes[5] == std::byte{5});
	CHECK(ByteBuffer().ToArray().IsEmpty());
}

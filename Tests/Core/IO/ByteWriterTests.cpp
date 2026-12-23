// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Shared/SameBytes.hpp>

#include <limits>

using namespace CR;

namespace {

enum class ETestSmall : uint8
{
	A = 3,
	B = 200,
};

enum class ETestWide : uint64
{
	Big = 0x0102030405060708ull,
};

} // namespace

TEST_CASE("ByteWriter writes integers little-endian, byte by byte")
{
	ByteWriter writer;
	writer.Write(uint16(0x0102));
	writer.Write(uint32(0x03040506));
	writer.Write(uint64(0x0708090A0B0C0D0Eull));
	writer.Write(int8(-1));

	const uint8 expected[] = {0x02, 0x01, 0x06, 0x05, 0x04, 0x03, 0x0E, 0x0D, 0x0C, 0x0B, 0x0A, 0x09, 0x08, 0x07, 0xFF};
	CHECK(SameBytes(writer.View(), expected, sizeof(expected)));
	CHECK(writer.Position() == sizeof(expected));
}

TEST_CASE("Everything ByteWriter writes, MemoryByteReader reads back")
{
	ByteWriter writer;
	writer.Write(uint8(250));
	writer.Write(int16(-12345));
	writer.Write(uint16(54321));
	writer.Write(int32(std::numeric_limits<int32>::min()));
	writer.Write(uint32(0xDEADBEEF));
	writer.Write(int64(-1234567890123ll));
	writer.Write(uint64(std::numeric_limits<uint64>::max()));
	writer.Write(float32(1.5f));
	writer.Write(float64(-2.25));
	writer.Write(true);
	writer.Write(false);
	writer.Write(ETestSmall::B);
	writer.Write(ETestWide::Big);
	writer.WriteString("Hello, \xC3\xA9t\xC3\xA9");
	writer.WriteString("");
	const uint8 raw[] = {9, 8, 7};
	writer.WriteView(ConstByteView(reinterpret_cast<const std::byte*>(raw), sizeof(raw)));
	Array<uint32> numbers;
	numbers.PushBack(1);
	numbers.PushBack(70000);
	writer.WriteCountedArray(numbers);

	MemoryByteReader reader(writer.View());
	uint8 u8 = 0;
	int16 i16 = 0;
	uint16 u16 = 0;
	int32 i32 = 0;
	uint32 u32 = 0;
	int64 i64 = 0;
	uint64 u64 = 0;
	float32 f32 = 0;
	float64 f64 = 0;
	uint8 b_true = 9;
	uint8 b_false = 9;
	ETestSmall small = ETestSmall::A;
	ETestWide wide = {};

	REQUIRE(reader.Read(u8));
	REQUIRE(reader.Read(i16));
	REQUIRE(reader.Read(u16));
	REQUIRE(reader.Read(i32));
	REQUIRE(reader.Read(u32));
	REQUIRE(reader.Read(i64));
	REQUIRE(reader.Read(u64));
	REQUIRE(reader.Read(f32));
	REQUIRE(reader.Read(f64));
	REQUIRE(reader.Read(b_true));
	REQUIRE(reader.Read(b_false));
	REQUIRE(reader.Read(small));
	REQUIRE(reader.Read(wide));
	CHECK(u8 == 250);
	CHECK(i16 == -12345);
	CHECK(u16 == 54321);
	CHECK(i32 == std::numeric_limits<int32>::min());
	CHECK(u32 == 0xDEADBEEF);
	CHECK(i64 == -1234567890123ll);
	CHECK(u64 == std::numeric_limits<uint64>::max());
	CHECK(f32 == 1.5f);
	CHECK(f64 == -2.25);
	CHECK(b_true == 1);
	CHECK(b_false == 0);
	CHECK(small == ETestSmall::B);
	CHECK(wide == ETestWide::Big);

	uint32 length = 0;
	ConstByteView text;
	REQUIRE(reader.Read(length));
	REQUIRE(reader.ReadView(length, text));
	CHECK(StringView(reinterpret_cast<const char*>(text.Data()), text.Size()) == "Hello, \xC3\xA9t\xC3\xA9");
	REQUIRE(reader.Read(length));
	CHECK(length == 0);

	ConstByteView raw_back;
	REQUIRE(reader.ReadView(3, raw_back));
	CHECK(SameBytes(raw_back, raw, sizeof(raw)));

	uint32 numbers_count = 0;
	REQUIRE(reader.Read(numbers_count));
	REQUIRE(numbers_count == 2);
	uint32 first = 0;
	uint32 second = 0;
	REQUIRE(reader.Read(first));
	REQUIRE(reader.Read(second));
	CHECK(first == 1);
	CHECK(second == 70000);
	CHECK(reader.Remaining() == 0);
}

TEST_CASE("ByteWriter hands over its buffer and starts again empty")
{
	ByteWriter writer;
	writer.Write(uint32(7));
	ByteBuffer taken = writer.TakeBuffer();
	CHECK(taken.Size() == 4);
	CHECK(writer.Size() == 0);

	writer.Write(uint8(1));
	writer.Clear();
	CHECK(writer.Size() == 0);
	CHECK(writer.View().IsEmpty());
}

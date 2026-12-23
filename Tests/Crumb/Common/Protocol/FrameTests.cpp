// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/ByteWriter.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/MemoryFrameStream.hpp>
#include <Shared/SameBytes.hpp>

using namespace CR;

namespace {

ConstByteView BytesOf(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}

void WriteRawHeader(FrameStream& stream, uint32 size, uint16 type, uint16 flags, uint64 request_id)
{
	ByteWriter writer;
	writer.Write(size);
	writer.Write(type);
	writer.Write(flags);
	writer.Write(request_id);
	REQUIRE(stream.WriteAll(writer.View()).has_value());
}

} // namespace

TEST_CASE("A frame header is 16 little-endian bytes written field by field")
{
	FrameHeader header;
	header.Size = 0x00020304;
	header.Type = EMessageType::Login;
	header.Flags = EFrameFlags::More | EFrameFlags::Error;
	header.RequestId = 0x1122334455667788ull;

	std::byte bytes[kFrameHeaderSize];
	EncodeFrameHeader(header, bytes);
	const uint8 expected[] = {
		0x04,
		0x03,
		0x02,
		0x00,
		0x01,
		0x01,
		0x03,
		0x00,
		0x88,
		0x77,
		0x66,
		0x55,
		0x44,
		0x33,
		0x22,
		0x11};
	CHECK(SameBytes(ConstByteView(bytes, sizeof(bytes)), expected, sizeof(expected)));

	Result<FrameHeader> decoded = DecodeFrameHeader(ConstByteView(bytes, sizeof(bytes)));
	REQUIRE(decoded.has_value());
	CHECK(*decoded == header);
	CHECK(kMaxFramePayload == 8 * 1024 * 1024);
}

TEST_CASE("Frames round trip over the in-memory pipe in both directions")
{
	MemoryFramePipe pipe;
	REQUIRE(WriteFrame(pipe.Client(), EMessageType::Hello, EFrameFlags::None, 7, BytesOf("hello")).has_value());
	REQUIRE(WriteFrame(pipe.Client(), EMessageType::Logout, EFrameFlags::None, 8, ConstByteView()).has_value());

	Result<Frame> first = ReadFrame(pipe.Server());
	REQUIRE(first.has_value());
	CHECK(first->Header.Type == EMessageType::Hello);
	CHECK(first->Header.Flags == EFrameFlags::None);
	CHECK(first->Header.RequestId == 7);
	CHECK(first->Header.Size == 5);
	CHECK(SameBytes(first->Payload.ToByteView(), BytesOf("hello")));

	Result<Frame> second = ReadFrame(pipe.Server());
	REQUIRE(second.has_value());
	CHECK(second->Header.Type == EMessageType::Logout);
	CHECK(second->Payload.Size() == 0);
	CHECK(pipe.PendingToServer() == 0);

	ByteBuffer large(kMaxFramePayload);
	large[12345] = std::byte{0x5A};
	REQUIRE(WriteFrame(pipe.Server(), EMessageType::GetChunks, EFrameFlags::More, 9, large.ToByteView()).has_value());
	REQUIRE(WriteFrame(pipe.Server(), EMessageType::GetChunks, EFrameFlags::None, 9, BytesOf("end")).has_value());

	Result<Frame> big = ReadFrame(pipe.Client());
	REQUIRE(big.has_value());
	CHECK(big->Header.Flags == EFrameFlags::More);
	CHECK(SameBytes(big->Payload.ToByteView(), large.ToByteView()));
	Result<Frame> last = ReadFrame(pipe.Client());
	REQUIRE(last.has_value());
	CHECK(last->Header.Flags == EFrameFlags::None);
}

TEST_CASE("Writing a frame refuses an oversized payload and unknown flags before sending anything")
{
	MemoryFramePipe pipe;
	ByteBuffer too_large(kMaxFramePayload + 1);
	Result<> oversized =
		WriteFrame(pipe.Client(), EMessageType::PutChunks, EFrameFlags::None, 1, too_large.ToByteView());
	REQUIRE_FALSE(oversized.has_value());
	CHECK(oversized.error().Message().Contains("PutChunks"));

	Result<> bad_flags =
		WriteFrame(pipe.Client(), EMessageType::Hello, static_cast<EFrameFlags>(0x8), 1, ConstByteView());
	CHECK_FALSE(bad_flags.has_value());
	CHECK(pipe.PendingToServer() == 0);
}

TEST_CASE("Reading a frame refuses an oversized size before allocating, unknown flags, truncation and garbage")
{
	SUBCASE("A size past the maximum is refused from the header alone")
	{
		MemoryFramePipe pipe;
		WriteRawHeader(pipe.Client(), 0xFFFFFFFFu, 0x0100, 0, 1);
		Result<Frame> frame = ReadFrame(pipe.Server());
		REQUIRE_FALSE(frame.has_value());
		CHECK(frame.error().Message().Contains("4294967295"));

		MemoryFramePipe one_over;
		WriteRawHeader(one_over.Client(), kMaxFramePayload + 1, 0x0100, 0, 1);
		CHECK_FALSE(ReadFrame(one_over.Server()).has_value());
	}

	SUBCASE("A size of exactly the maximum is read")
	{
		MemoryFramePipe pipe;
		WriteRawHeader(pipe.Client(), kMaxFramePayload, 0x0600, 0, 1);
		ByteBuffer payload(kMaxFramePayload);
		REQUIRE(pipe.Client().WriteAll(payload.ToByteView()).has_value());
		Result<Frame> frame = ReadFrame(pipe.Server());
		REQUIRE(frame.has_value());
		CHECK(frame->Payload.Size() == kMaxFramePayload);
	}

	SUBCASE("Unknown flag bits are refused")
	{
		for (const uint16 flags : {uint16(0x4), uint16(0x8000), uint16(0xFFFF)})
		{
			MemoryFramePipe pipe;
			WriteRawHeader(pipe.Client(), 0, 0x0100, flags, 1);
			Result<Frame> frame = ReadFrame(pipe.Server());
			REQUIRE_FALSE(frame.has_value());
			CHECK(frame.error().Message().Contains("flag"));
		}
	}

	SUBCASE("A cut-off header fails")
	{
		MemoryFramePipe pipe;
		const uint8 partial[] = {5, 0, 0, 0, 0, 1, 0};
		REQUIRE(pipe.Client().WriteAll(ConstByteView(reinterpret_cast<const std::byte*>(partial), 7)).has_value());
		CHECK_FALSE(ReadFrame(pipe.Server()).has_value());
	}

	SUBCASE("A cut-off payload fails")
	{
		MemoryFramePipe pipe;
		WriteRawHeader(pipe.Client(), 100, 0x0100, 0, 1);
		REQUIRE(pipe.Client().WriteAll(BytesOf("only a few bytes")).has_value());
		Result<Frame> frame = ReadFrame(pipe.Server());
		REQUIRE_FALSE(frame.has_value());
		CHECK(frame.error().Message().Contains("closed"));
	}

	SUBCASE("An empty stream fails")
	{
		MemoryFramePipe pipe;
		CHECK_FALSE(ReadFrame(pipe.Server()).has_value());
	}

	SUBCASE("Garbage bytes fail without a large allocation")
	{
		MemoryFramePipe pipe;
		uint8 garbage[64];

		for (size_t index = 0; index < sizeof(garbage); ++index)
		{
			garbage[index] = static_cast<uint8>(0xA7 ^ (index * 37));
		}

		REQUIRE(pipe.Client().WriteAll(ConstByteView(reinterpret_cast<const std::byte*>(garbage), 64)).has_value());
		CHECK_FALSE(ReadFrame(pipe.Server()).has_value());
	}
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/Frame.hpp>

#include <Core/Format.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>

#include <bit>
#include <utility>

namespace CR {

namespace {

constexpr size_t kStackCoalescedPayloadSize = 4 * kKiB;
constexpr size_t kCoalescedPayloadSize = 64 * kKiB;

static_assert(
	ChunkerSettings::kMaxChunkSizeLimit + kMiB <= kMaxFramePayload,
	"A chunk at its largest must fit one frame with room for the rest of its message");

template <typename T>
CR_FORCEINLINE T ToLittleEndian(T value)
{
	if constexpr (std::endian::native == std::endian::big && sizeof(T) > 1)
	{
		return std::byteswap(value);
	}
	else
	{
		return value;
	}
}

Result<> CheckFlags(EFrameFlags flags)
{
	const EFrameFlags unknown = flags & ~kAllFrameFlags;

	if (unknown != EFrameFlags::None)
	{
		return CR_MAKE_ERROR("A frame has flag bits {:#x} this build doesn't know", std::to_underlying(unknown));
	}

	return {};
}

} // namespace

void EncodeFrameHeader(const FrameHeader& header, std::byte (&out_bytes)[kFrameHeaderSize])
{
	const uint32 size = ToLittleEndian(header.Size);
	const uint16 type = ToLittleEndian(std::to_underlying(header.Type));
	const uint16 flags = ToLittleEndian(std::to_underlying(header.Flags));
	const uint64 request_id = ToLittleEndian(header.RequestId);

	Memory::Copy<void>(out_bytes, &size, sizeof(size));
	Memory::Copy<void>(out_bytes + 4, &type, sizeof(type));
	Memory::Copy<void>(out_bytes + 6, &flags, sizeof(flags));
	Memory::Copy<void>(out_bytes + 8, &request_id, sizeof(request_id));
}

Result<FrameHeader> DecodeFrameHeader(ConstByteView bytes)
{
	MemoryByteReader reader(bytes);
	FrameHeader header;

	if (!reader.Read(header.Size) || !reader.Read(header.Type) || !reader.Read(header.Flags) || !reader.Read(header.RequestId))
	{
		return CR_MAKE_ERROR("A frame header is cut off at {} of its {} bytes", bytes.Size(), kFrameHeaderSize);
	}

	if (header.Size > kMaxFramePayload)
	{
		return CR_MAKE_ERROR(
			"A frame says its payload is {} bytes, more than the {} a frame may hold",
			header.Size,
			kMaxFramePayload);
	}

	CR_TRY(CheckFlags(header.Flags));

	return header;
}

Result<> WriteFrame(
	FrameStream& stream,
	EMessageType type,
	EFrameFlags flags,
	uint64 request_id,
	ConstByteView payload)
{
	if (payload.Size() > kMaxFramePayload)
	{
		return CR_MAKE_ERROR(
			"A {} message is {} bytes, more than the {} a frame may hold",
			type,
			payload.Size(),
			kMaxFramePayload);
	}

	CR_TRY(CheckFlags(flags));

	FrameHeader header;
	header.Size = static_cast<uint32>(payload.Size());
	header.Type = type;
	header.Flags = flags;
	header.RequestId = request_id;

	std::byte header_bytes[kFrameHeaderSize];
	EncodeFrameHeader(header, header_bytes);

	if (payload.Size() <= kStackCoalescedPayloadSize)
	{
		std::byte coalesced[kFrameHeaderSize + kStackCoalescedPayloadSize];
		Memory::Copy(coalesced, header_bytes, kFrameHeaderSize);

		if (!payload.IsEmpty())
		{
			Memory::Copy(coalesced + kFrameHeaderSize, payload.Data(), payload.Size());
		}

		return stream.WriteAll(ConstByteView(coalesced, kFrameHeaderSize + payload.Size()));
	}

	if (payload.Size() <= kCoalescedPayloadSize)
	{
		ByteBuffer whole(kFrameHeaderSize + payload.Size(), false);
		whole.Write(kFrameHeaderSize, 0, header_bytes);
		whole.Write(payload.Size(), kFrameHeaderSize, payload.Data());

		return stream.WriteAll(whole.ToByteView());
	}

	CR_TRY(stream.WriteAll(ConstByteView(header_bytes, kFrameHeaderSize)));

	return stream.WriteAll(payload);
}

Result<> WriteFramedWriter(
	FrameStream& stream,
	EMessageType type,
	EFrameFlags flags,
	uint64 request_id,
	ByteWriter& writer)
{
	CR_ASSERT(writer.Size() >= kFrameHeaderSize, "WriteFramedWriter called without reserved header space");
	const size_t payload_size = writer.Size() - kFrameHeaderSize;

	if (payload_size > kMaxFramePayload)
	{
		return CR_MAKE_ERROR(
			"A {} message is {} bytes, more than the {} a frame may hold",
			type,
			payload_size,
			kMaxFramePayload);
	}

	CR_TRY(CheckFlags(flags));

	FrameHeader header;
	header.Size = static_cast<uint32>(payload_size);
	header.Type = type;
	header.Flags = flags;
	header.RequestId = request_id;

	std::byte header_bytes[kFrameHeaderSize];
	EncodeFrameHeader(header, header_bytes);
	writer.WriteAt(0, header_bytes, kFrameHeaderSize);

	return stream.WriteAll(writer.View());
}

Result<Frame> ReadFrame(FrameStream& stream, uint32 max_payload)
{
	std::byte header_bytes[kFrameHeaderSize];
	CR_TRY(stream.ReadExact(ByteView(header_bytes, kFrameHeaderSize)));

	Frame frame;
	CR_TRY_ASSIGN(frame.Header, DecodeFrameHeader(ConstByteView(header_bytes, kFrameHeaderSize)));

	if (frame.Header.Size > max_payload)
	{
		return CR_MAKE_ERROR(
			"A frame says its payload is {} bytes, more than the {} allowed right now",
			frame.Header.Size,
			max_payload);
	}

	if (frame.Header.Size != 0)
	{
		frame.Payload = ByteBuffer(frame.Header.Size, false);
		CR_TRY(stream.ReadExact(frame.Payload.ToByteView()));
	}

	return frame;
}

} // namespace CR

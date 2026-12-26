// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>

namespace CR {

class ByteWriter;
class FrameStream;

CR_DECLARE_FLAGS_TYPED(EFrameFlags, uint16, None = 0x0, More = 0x1, Error = 0x2);

inline constexpr EFrameFlags kAllFrameFlags = EFrameFlags::More | EFrameFlags::Error;

inline constexpr uint32 kMaxFramePayload = 8 * kMiB;
inline constexpr size_t kFrameHeaderSize = 16;

struct FrameHeader
{
	uint32 Size = 0;
	EMessageType Type = {};
	EFrameFlags Flags = {};
	uint64 RequestId = 0;

	bool operator==(const FrameHeader& other) const = default;
};

struct Frame
{
	FrameHeader Header;
	ByteBuffer Payload;
};

void EncodeFrameHeader(const FrameHeader& header, std::byte (&out_bytes)[kFrameHeaderSize]);

Result<FrameHeader> DecodeFrameHeader(ConstByteView bytes);

Result<> WriteFrame(
	FrameStream& stream,
	EMessageType type,
	EFrameFlags flags,
	uint64 request_id,
	ConstByteView payload);

Result<> WriteFramedWriter(
	FrameStream& stream,
	EMessageType type,
	EFrameFlags flags,
	uint64 request_id,
	ByteWriter& writer);

Result<Frame> ReadFrame(FrameStream& stream, uint32 max_payload = kMaxFramePayload);

} // namespace CR

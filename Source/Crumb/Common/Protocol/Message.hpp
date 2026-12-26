// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Format.hpp>
#include <Core/IO/ByteReader.hpp>
#include <Core/IO/ByteWriter.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Core/Result.hpp>
#include <Crumb/Common/Protocol/ErrorCode.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Common/Protocol/MessageType.hpp>
#include <Crumb/Common/Protocol/RemoteError.hpp>
#include <Crumb/Common/Protocol/WireReading.hpp>

#include <concepts>
#include <utility>

namespace CR {

class FrameStream;

template <typename T>
concept IsMessage = std::default_initializable<T> &&
                    requires(const T& message, T& out_message, ByteWriter& writer, MemoryByteReader& reader) {
						{ T::kType } -> std::convertible_to<EMessageType>;
						message.Write(writer);
						{ out_message.Read(reader) } -> std::same_as<Result<>>;
					};

template <IsMessage T>
Result<> SendMessage(FrameStream& stream, uint64 request_id, const T& message, EFrameFlags flags = EFrameFlags::None)
{
	ByteWriter writer;
	writer.Skip(kFrameHeaderSize);
	message.Write(writer);

	return WriteFramedWriter(stream, T::kType, flags, request_id, writer);
}

Result<> SendError(
	FrameStream& stream,
	uint64 request_id,
	EMessageType request_type,
	EErrorCode code,
	StringView message,
	Span<const String> paths = {});

template <IsMessage T>
Result<T> DecodeMessage(ConstByteView payload)
{
	MemoryByteReader reader(payload);
	T message;
	Result<> read = message.Read(reader);

	if (!read)
	{
		return CR_MAKE_ERROR("A {} message can't be read: {}", T::kType, read.error().Message());
	}

	CR_TRY(CheckWireEnd(reader, GetEnum<EMessageType>().NameOf(T::kType)));

	return message;
}

Result<Frame, RemoteError> ReceiveResponseFrame(FrameStream& stream, uint64 request_id, EMessageType expected_type);

template <IsMessage T>
Result<T, RemoteError> ReceiveMessage(FrameStream& stream, uint64 request_id, bool& out_more)
{
	out_more = false;
	CR_TRY_ASSIGN(const Frame frame, ReceiveResponseFrame(stream, request_id, T::kType));
	CR_TRY_ASSIGN(T message, DecodeMessage<T>(frame.Payload.ToByteView()));
	out_more = HasAnyFlag(frame.Header.Flags, EFrameFlags::More);

	return message;
}

template <IsMessage T>
Result<T, RemoteError> ReceiveMessage(FrameStream& stream, uint64 request_id)
{
	bool more = false;
	CR_TRY_ASSIGN(T message, ReceiveMessage<T>(stream, request_id, more));

	if (more)
	{
		return RemoteError(CR_MAKE_ERROR("A {} response has more frames than the one expected", T::kType));
	}

	return message;
}

template <IsMessage T, typename F>
Result<size_t, RemoteError> ReceiveMessageStream(FrameStream& stream, uint64 request_id, F&& on_frame)
{
	size_t count = 0;
	bool more = true;

	while (more)
	{
		CR_TRY_ASSIGN(T message, ReceiveMessage<T>(stream, request_id, more));
		++count;
		Result<> handled = on_frame(std::move(message));

		if (!handled)
		{
			while (more)
			{
				CR_TRY_ASSIGN(const Frame frame, ReceiveResponseFrame(stream, request_id, T::kType));
				more = HasAnyFlag(frame.Header.Flags, EFrameFlags::More);
			}

			return RemoteError(std::move(handled.error()));
		}
	}

	return count;
}

} // namespace CR

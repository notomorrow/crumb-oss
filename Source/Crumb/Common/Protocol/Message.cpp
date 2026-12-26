// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/Message.hpp>

#include <Core/Utf8.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/ErrorMessage.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>

namespace CR {

Result<> SendError(
	FrameStream& stream,
	uint64 request_id,
	EMessageType request_type,
	EErrorCode code,
	StringView message,
	Span<const String> paths)
{
	ErrorMessage error;
	error.Code = code;
	error.Message = TruncateUtf8(message, kMaxWireTextSize);
	error.Paths.Reserve(paths.Size() < kMaxErrorPaths ? paths.Size() : kMaxErrorPaths);

	for (size_t index = 0; index < paths.Size() && index < kMaxErrorPaths; ++index)
	{
		error.Paths.PushBack(String(TruncateUtf8(paths[index].View(), kMaxDepotPathSize)));
	}

	ByteWriter writer;
	writer.Skip(kFrameHeaderSize);
	error.Write(writer);

	return WriteFramedWriter(stream, request_type, EFrameFlags::Error, request_id, writer);
}

Result<Frame, RemoteError> ReceiveResponseFrame(FrameStream& stream, uint64 request_id, EMessageType expected_type)
{
	CR_TRY_ASSIGN(Frame frame, ReadFrame(stream));

	if (frame.Header.RequestId != request_id)
	{
		return RemoteError(CR_MAKE_ERROR(
			"A response answers request {} where request {} was expected",
			frame.Header.RequestId,
			request_id));
	}

	if (HasAnyFlag(frame.Header.Flags, EFrameFlags::Error))
	{
		if (HasAnyFlag(frame.Header.Flags, EFrameFlags::More))
		{
			return RemoteError(CR_MAKE_ERROR("An Error response frame can't also set More"));
		}

		CR_TRY_ASSIGN(ErrorMessage error, DecodeMessage<ErrorMessage>(frame.Payload.ToByteView()));

		return RemoteError(error.Code, std::move(error.Message)).WithPaths(std::move(error.Paths));
	}

	if (frame.Header.Type != expected_type)
	{
		return RemoteError(CR_MAKE_ERROR(
			"A response is a {} message where a {} message was expected",
			frame.Header.Type,
			expected_type));
	}

	return frame;
}

} // namespace CR

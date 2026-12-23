// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Protocol/SocketFrameStream.hpp>

#include <Core/Format.hpp>

namespace CR {

Result<> SocketFrameStream::ReadExact(ByteView out_bytes)
{
	size_t received = 0;

	while (received < out_bytes.Size())
	{
		CR_TRY_ASSIGN(
			const size_t count,
			mSocket.Receive(ByteView(out_bytes.Data() + received, out_bytes.Size() - received)));

		if (count == 0)
		{
			return CR_MAKE_ERROR(
				"The connection closed after {} of the {} bytes expected",
				received,
				out_bytes.Size());
		}

		received += count;
	}

	return {};
}

Result<> SocketFrameStream::WriteAll(ConstByteView bytes)
{
	return mSocket.SendAll(bytes);
}

} // namespace CR

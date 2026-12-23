// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Net/NetSocketTCP.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>

#include <utility>

namespace CR {

class SocketFrameStream final : public FrameStream
{
public:
	explicit SocketFrameStream(NetSocketTCP socket) : mSocket(std::move(socket)) {}

	Result<> ReadExact(ByteView out_bytes) override;
	Result<> WriteAll(ConstByteView bytes) override;

	CR_FORCEINLINE NetSocketTCP& Socket()
	{
		return mSocket;
	}

private:
	NetSocketTCP mSocket;
};

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Memory/ByteBuffer.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>

namespace CR {



class MemoryFramePipe
{
public:
	MemoryFramePipe();
	MemoryFramePipe(const MemoryFramePipe&) = delete;
	MemoryFramePipe& operator=(const MemoryFramePipe&) = delete;

	CR_FORCEINLINE FrameStream& Client()
	{
		return mClient;
	}

	CR_FORCEINLINE FrameStream& Server()
	{
		return mServer;
	}

	
	size_t PendingToServer() const;

	
	size_t PendingToClient() const;

private:
	struct Channel
	{
		ByteBuffer Bytes;
		size_t ReadOffset = 0;
	};

	class End final : public FrameStream
	{
	public:
		End(Channel& in, Channel& out) : mIn(in), mOut(out) {}

		Result<> ReadExact(ByteView out_bytes) override;
		Result<> WriteAll(ConstByteView bytes) override;

	private:
		Channel& mIn;
		Channel& mOut;
	};

	Channel mToServer;
	Channel mToClient;
	End mClient;
	End mServer;
};

} // namespace CR

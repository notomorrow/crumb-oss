// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Net/NetSocketTCP.hpp>
#include <Core/Result.hpp>
#include <Core/Threads/SpinLock.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Protocol/FrameStream.hpp>

#include <atomic>

namespace CR {




class ServerSocketStream final : public FrameStream
{
public:
	
	static constexpr uint32 kPollMilliseconds = 100;

	
	static constexpr uint32 kStalledReadMilliseconds = 60'000;

	
	static constexpr uint32 kMaxReadMilliseconds = 5 * 60'000;

	
	static constexpr uint32 kStalledWriteMilliseconds = 60'000;

	
	
	ServerSocketStream(NetSocketTCP socket, const std::atomic<bool>& stopping);

	Result<> ReadExact(ByteView out_bytes) override;
	Result<> WriteAll(ConstByteView bytes) override;

	
	
	Result<bool> WaitForRequest(uint32 idle_milliseconds);

	
	CR_FORCEINLINE bool IsBroken() const
	{
		return mbBroken;
	}

	
	
	void Shutdown();

	void Close();

private:
	NetSocketTCP mSocket;
	
	SpinLock mCloseLock;
	const std::atomic<bool>& mStopping;
	bool mbBroken = false;
};

} // namespace CR

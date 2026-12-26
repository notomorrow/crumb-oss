// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Server/Session/ServerSocketStream.hpp>

#include <Core/Format.hpp>
#include <Core/Threads/LockGuard.hpp>
#include <Core/Time.hpp>

#include <utility>

namespace CR {

ServerSocketStream::ServerSocketStream(NetSocketTCP socket, const std::atomic<bool>& stopping)
	: mSocket(std::move(socket)), mStopping(stopping)
{
	(void)mSocket.SetSendTimeout(kStalledWriteMilliseconds);
	(void)mSocket.SetReceiveTimeout(kPollMilliseconds);
}

Result<> ServerSocketStream::ReadExact(ByteView out_bytes)
{
	size_t received = 0;
	const uint64 started = NowMilliseconds();
	uint64 last_progress = started;

	while (received < out_bytes.Size())
	{
		if (mStopping.load(std::memory_order_acquire))
		{
			mbBroken = true;

			return CR_MAKE_ERROR("The server is stopping");
		}

		Result<Optional<size_t>> count =
			mSocket.ReceiveOrTimeout(ByteView(out_bytes.Data() + received, out_bytes.Size() - received));

		if (!count.has_value())
		{
			mbBroken = true;

			return count.error();
		}

		if (!count->HasValue())
		{
			if (mStopping.load(std::memory_order_acquire))
			{
				mbBroken = true;

				return CR_MAKE_ERROR("The server is stopping");
			}

			const uint64 now = NowMilliseconds();

			if (now - started >= kMaxReadMilliseconds)
			{
				mbBroken = true;

				return CR_MAKE_ERROR(
					"The connection took more than {} seconds to send one frame",
					kMaxReadMilliseconds / 1000);
			}

			if (now - last_progress >= kStalledReadMilliseconds)
			{
				mbBroken = true;

				return CR_MAKE_ERROR(
					"The connection sent nothing for {} seconds in the middle of a frame",
					kStalledReadMilliseconds / 1000);
			}

			continue;
		}

		if (**count == 0)
		{
			mbBroken = true;

			return CR_MAKE_ERROR("The connection closed after {} of the {} bytes expected", received, out_bytes.Size());
		}

		received += **count;

		if (received < out_bytes.Size())
		{
			const uint64 now = NowMilliseconds();
			last_progress = now;

			if (now - started >= kMaxReadMilliseconds)
			{
				mbBroken = true;

				return CR_MAKE_ERROR(
					"The connection took more than {} seconds to send one frame",
					kMaxReadMilliseconds / 1000);
			}
		}
	}

	return {};
}

Result<> ServerSocketStream::WriteAll(ConstByteView bytes)
{
	Result<> sent = mSocket.SendAll(bytes);

	if (!sent.has_value())
	{
		mbBroken = true;
	}

	return sent;
}

Result<bool> ServerSocketStream::WaitForRequest(uint32 idle_milliseconds)
{
	const uint64 start = NowMilliseconds();

	while (true)
	{
		if (mStopping.load(std::memory_order_acquire))
		{
			return CR_MAKE_ERROR("The server is stopping");
		}

		Result<bool> readable = mSocket.WaitReadable(kPollMilliseconds);

		if (!readable.has_value())
		{
			mbBroken = true;

			return readable.error();
		}

		if (*readable)
		{
			return true;
		}

		if (NowMilliseconds() - start >= idle_milliseconds)
		{
			return false;
		}
	}
}

void ServerSocketStream::Shutdown()
{
	UniqueLock lock(mCloseLock);
	mSocket.Shutdown();
}

void ServerSocketStream::Close()
{
	UniqueLock lock(mCloseLock);
	mSocket.Close();
}

} // namespace CR

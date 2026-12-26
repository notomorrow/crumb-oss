// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Net/NetAddress.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

namespace CR {

class NetSocketTCP
{
public:
	NetSocketTCP() = default;
	NetSocketTCP(const NetSocketTCP&) = delete;
	NetSocketTCP& operator=(const NetSocketTCP&) = delete;
	NetSocketTCP(NetSocketTCP&& other) noexcept;
	NetSocketTCP& operator=(NetSocketTCP&& other) noexcept;
	~NetSocketTCP();

	Result<> Listen(uint16 port, bool loopback_only = true, int32 backlog = 8);
	Result<> ListenIPv6(uint16 port, bool loopback_only = true, int32 backlog = 8);

	Result<bool> WaitReadable(uint32 timeout_ms) const;
	Result<bool> WaitWritable(uint32 timeout_ms) const;

	Result<NetSocketTCP> Accept();

	Result<> Connect(const NetAddress& address);
	Result<> ConnectToHost(StringView host, uint16 port);

	Result<size_t> Receive(ByteView out_bytes);

	Result<Optional<size_t>> ReceiveOrTimeout(ByteView out_bytes);

	Result<> SendAll(ConstByteView bytes);
	Result<> SetSendTimeout(uint32 timeout_ms);
	Result<> SetReceiveTimeout(uint32 timeout_ms);

	Result<> SetNoDelay(bool no_delay);
	Result<> SetKeepAlive(bool keep_alive);

	void Shutdown() const;

	void Close();

	uint16 GetLocalPort() const;

	CR_FORCEINLINE bool IsValid() const
	{
		return mHandle != kInvalidHandle;
	}

private:
#if CR_PLATFORM_WINDOWS
	using SocketHandle = uintptr_t;
	static constexpr SocketHandle kInvalidHandle = ~uintptr_t(0);
#else
	using SocketHandle = int;
	static constexpr SocketHandle kInvalidHandle = -1;
#endif

	Result<> Open(int family);

	Result<> BindAndListen(const void* address, size_t address_size, uint16 port, int32 backlog);

	void ApplyConnectedDefaults();

	Result<bool> Wait(int16 events, uint32 timeout_ms) const;

private:
	SocketHandle mHandle = kInvalidHandle;
};

} // namespace CR

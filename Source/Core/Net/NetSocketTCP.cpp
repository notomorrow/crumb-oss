// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/Net/NetSocketTCP.hpp>

#include <Core/Containers/String.hpp>
#include <Core/Format.hpp>
#include <Core/Net/NetPlatform.hpp>
#include <Core/Time.hpp>

#include <algorithm>
#include <utility>

namespace CR {

namespace {

constexpr size_t kMaxChunkBytes = 1u << 30;

#if CR_PLATFORM_WINDOWS
constexpr size_t kMaxSendBytes = 256 * 1024;
#else
constexpr size_t kMaxSendBytes = kMaxChunkBytes;
#endif

#if CR_PLATFORM_LINUX
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

bool IsTimeoutError(int error)
{
#if CR_PLATFORM_WINDOWS
	return error == WSAETIMEDOUT || error == WSAEWOULDBLOCK;
#else
	return error == EAGAIN || error == EWOULDBLOCK;
#endif
}

bool IsInterruptedError(int error)
{
#if CR_PLATFORM_WINDOWS
	return error == WSAEINTR || error == WSA_OPERATION_ABORTED;
#else
	return error == EINTR;
#endif
}

bool IsShutdownError([[maybe_unused]] int error)
{
#if CR_PLATFORM_WINDOWS
	return error == WSAESHUTDOWN;
#else
	return false;
#endif
}

template <typename THandle, typename TValue>
bool SetSocketOption(THandle handle, int level, int option, const TValue& value)
{
	return setsockopt(handle, level, option, reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
}

template <typename THandle>
bool SetTimeoutOption(THandle handle, int option, uint32 timeout_ms)
{
#if CR_PLATFORM_WINDOWS
	const DWORD timeout = timeout_ms;
#else
	timeval timeout{};
	timeout.tv_sec = static_cast<decltype(timeout.tv_sec)>(timeout_ms / 1000);
	timeout.tv_usec = static_cast<decltype(timeout.tv_usec)>((timeout_ms % 1000) * 1000);
#endif

	return SetSocketOption(handle, SOL_SOCKET, option, timeout);
}

} // namespace

NetSocketTCP::NetSocketTCP(NetSocketTCP&& other) noexcept : mHandle(std::exchange(other.mHandle, kInvalidHandle)) {}

NetSocketTCP& NetSocketTCP::operator=(NetSocketTCP&& other) noexcept
{
	if (this != &other)
	{
		Close();
		mHandle = std::exchange(other.mHandle, kInvalidHandle);
	}

	return *this;
}

NetSocketTCP::~NetSocketTCP()
{
	Close();
}

Result<> NetSocketTCP::Open(int family)
{
	if (!InitializeNetPlatform())
	{
		return Error("The socket library can't start");
	}

#if CR_PLATFORM_WINDOWS
	constexpr DWORD kSocketFlags = WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT;
	mHandle = WSASocketW(family, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, kSocketFlags);
#elif CR_PLATFORM_MACOS
	mHandle = socket(family, SOCK_STREAM, IPPROTO_TCP);
#else
	mHandle = socket(family, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
#endif

	if (mHandle == kInvalidHandle)
	{
		return Error(Format("Failed to create a TCP socket (error {})", GetLastNetError()));
	}

#if CR_PLATFORM_MACOS
	if (!ConfigureNetSocket(mHandle))
	{
		const int error = GetLastNetError();
		Close();

		return Error(Format("Failed to configure a TCP socket (error {})", error));
	}
#endif

	return {};
}

Result<> NetSocketTCP::BindAndListen(const void* address, size_t address_size, uint16 port, int32 backlog)
{
	const int reuse = 1;

#if CR_PLATFORM_WINDOWS
	(void)SetSocketOption(mHandle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reuse);
#else
	(void)SetSocketOption(mHandle, SOL_SOCKET, SO_REUSEADDR, reuse);
#endif

	if (bind(mHandle, static_cast<const sockaddr*>(address), static_cast<int>(address_size)) != 0)
	{
		const int error = GetLastNetError();
		Close();

		return Error(Format("Failed to bind a TCP socket to port {} (error {})", port, error));
	}

	if (listen(mHandle, backlog) != 0)
	{
		const int error = GetLastNetError();
		Close();

		return Error(Format("Failed to listen on port {} (error {})", port, error));
	}

	return {};
}

Result<> NetSocketTCP::Listen(uint16 port, bool loopback_only, int32 backlog)
{
	Close();
	CR_TRY(Open(AF_INET));

	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(loopback_only ? INADDR_LOOPBACK : INADDR_ANY);
	address.sin_port = htons(port);

	return BindAndListen(&address, sizeof(address), port, backlog);
}

Result<> NetSocketTCP::ListenIPv6(uint16 port, bool loopback_only, int32 backlog)
{
	Close();
	CR_TRY(Open(AF_INET6));

	const int v6_only = loopback_only ? 1 : 0;

	if (!SetSocketOption(mHandle, IPPROTO_IPV6, IPV6_V6ONLY, v6_only))
	{
		const int error = GetLastNetError();
		Close();

		return Error(Format("Failed to make a TCP socket take IPv4 and IPv6 (error {})", error));
	}

	sockaddr_in6 address{};
	address.sin6_family = AF_INET6;
	address.sin6_addr = loopback_only ? in6addr_loopback : in6addr_any;
	address.sin6_port = htons(port);

	return BindAndListen(&address, sizeof(address), port, backlog);
}

Result<bool> NetSocketTCP::Wait(int16 events, uint32 timeout_ms) const
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	const uint64 deadline = NowMilliseconds() + timeout_ms;

#if CR_PLATFORM_WINDOWS
	WSAPOLLFD entry{};
#else
	pollfd entry{};
#endif
	entry.fd = mHandle;
	entry.events = events;

	for (;;)
	{
		const uint64 now = NowMilliseconds();
		const int wait_ms = now >= deadline ? 0 : static_cast<int>(std::min<uint64>(deadline - now, 0x7FFFFFFF));
		entry.revents = 0;

#if CR_PLATFORM_WINDOWS
		const int ready = WSAPoll(&entry, 1, wait_ms);
#else
		const int ready = poll(&entry, 1, wait_ms);
#endif

		if (ready < 0)
		{
			const int error = GetLastNetError();

			if (IsInterruptedError(error))
			{
				continue;
			}

			return Error(Format("Failed to wait on a TCP socket (error {})", error));
		}

		if (ready == 0)
		{
			return false;
		}

		if ((entry.revents & POLLNVAL) != 0)
		{
			return Error("Failed to wait on a TCP socket that isn't open");
		}

		return (entry.revents & (events | POLLERR | POLLHUP)) != 0;
	}
}

Result<bool> NetSocketTCP::WaitReadable(uint32 timeout_ms) const
{
	return Wait(POLLIN, timeout_ms);
}

Result<bool> NetSocketTCP::WaitWritable(uint32 timeout_ms) const
{
	return Wait(POLLOUT, timeout_ms);
}

Result<NetSocketTCP> NetSocketTCP::Accept()
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	NetSocketTCP connection;

#if CR_PLATFORM_WINDOWS
	connection.mHandle = accept(mHandle, nullptr, nullptr);
#elif CR_PLATFORM_MACOS
	connection.mHandle = accept(mHandle, nullptr, nullptr);
#else
	connection.mHandle = accept4(mHandle, nullptr, nullptr, SOCK_CLOEXEC);
#endif

	if (!connection.IsValid())
	{
		return Error(Format("Failed to accept a TCP connection (error {})", GetLastNetError()));
	}

#if CR_PLATFORM_MACOS
	if (!ConfigureNetSocket(connection.mHandle))
	{
		return Error(Format("Failed to configure an accepted TCP connection (error {})", GetLastNetError()));
	}
#endif

	connection.ApplyConnectedDefaults();

	return connection;
}

Result<> NetSocketTCP::Connect(const NetAddress& address)
{
	Close();
	CR_TRY(Open(AF_INET));

	sockaddr_in socket_address{};
	address.ToSockAddr(socket_address);

	if (connect(mHandle, reinterpret_cast<const sockaddr*>(&socket_address), sizeof(socket_address)) != 0)
	{
		const int error = GetLastNetError();
		Close();

		return Error(Format("Failed to connect to {} (error {})", address.ToString(), error));
	}

	ApplyConnectedDefaults();

	return {};
}

Result<> NetSocketTCP::ConnectToHost(StringView host, uint16 port)
{
	Close();

	if (!InitializeNetPlatform())
	{
		return Error("The socket library can't start");
	}

	addrinfo hints{};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;
	hints.ai_flags = AI_ADDRCONFIG;

	const String host_text(host);
	const String port_text = Format("{}", port);
	addrinfo* results = nullptr;
	const int resolved = getaddrinfo(host_text.CStr(), port_text.CStr(), &hints, &results);

	if (resolved != 0 || results == nullptr)
	{
		hints.ai_flags = 0;

		if (getaddrinfo(host_text.CStr(), port_text.CStr(), &hints, &results) != 0 || results == nullptr)
		{
			return Error(Format("Failed to resolve host: {}", host));
		}
	}

	int last_error = 0;

	for (const addrinfo* entry = results; entry != nullptr; entry = entry->ai_next)
	{
		if (entry->ai_family != AF_INET && entry->ai_family != AF_INET6)
		{
			continue;
		}

		if (!Open(entry->ai_family).has_value())
		{
			last_error = GetLastNetError();
			continue;
		}

		if (connect(mHandle, entry->ai_addr, static_cast<int>(entry->ai_addrlen)) == 0)
		{
			freeaddrinfo(results);
			ApplyConnectedDefaults();

			return {};
		}

		last_error = GetLastNetError();
		Close();
	}

	freeaddrinfo(results);

	return Error(Format("Failed to connect to {} port {} (error {})", host, port, last_error));
}

Result<size_t> NetSocketTCP::Receive(ByteView out_bytes)
{
	CR_TRY_ASSIGN(const Optional<size_t> count, ReceiveOrTimeout(out_bytes));

	if (!count.HasValue())
	{
		return Error("Timed out receiving on a TCP socket");
	}

	return *count;
}

Result<Optional<size_t>> NetSocketTCP::ReceiveOrTimeout(ByteView out_bytes)
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	const size_t size = std::min(out_bytes.Size(), kMaxChunkBytes);

	for (;;)
	{
		const auto received = recv(mHandle, reinterpret_cast<char*>(out_bytes.Data()), static_cast<int>(size), 0);

		if (received < 0)
		{
			const int error = GetLastNetError();

			if (IsInterruptedError(error))
			{
				continue;
			}

			if (IsShutdownError(error))
			{
				return Optional<size_t>(size_t(0));
			}

			if (IsTimeoutError(error))
			{
				return Optional<size_t>();
			}

			return Error(Format("Failed to receive on a TCP socket (error {})", error));
		}

		return Optional<size_t>(static_cast<size_t>(received));
	}
}

Result<> NetSocketTCP::SendAll(ConstByteView bytes)
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	size_t offset = 0;

	while (offset < bytes.Size())
	{
		const size_t size = std::min(bytes.Size() - offset, kMaxSendBytes);
		const char* data = reinterpret_cast<const char*>(bytes.Data() + offset);
		const auto sent = send(mHandle, data, static_cast<int>(size), kSendFlags);

		if (sent <= 0)
		{
			const int error = GetLastNetError();

			if (sent < 0 && IsInterruptedError(error))
			{
				continue;
			}

			if (sent < 0 && IsTimeoutError(error))
			{
				return Error(
					Format("Timed out sending on a TCP socket after {} of {} bytes", offset, bytes.Size()));
			}

			return Error(Format(
				"Failed to send on a TCP socket after {} of {} bytes (error {})",
				offset,
				bytes.Size(),
				error));
		}

		offset += static_cast<size_t>(sent);
	}

	return {};
}

Result<> NetSocketTCP::SetSendTimeout(uint32 timeout_ms)
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	if (!SetTimeoutOption(mHandle, SO_SNDTIMEO, timeout_ms))
	{
		return Error(Format("Failed to set a TCP socket's send timeout (error {})", GetLastNetError()));
	}

	return {};
}

Result<> NetSocketTCP::SetReceiveTimeout(uint32 timeout_ms)
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	if (!SetTimeoutOption(mHandle, SO_RCVTIMEO, timeout_ms))
	{
		return Error(Format("Failed to set a TCP socket's receive timeout (error {})", GetLastNetError()));
	}

	return {};
}

Result<> NetSocketTCP::SetNoDelay(bool no_delay)
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	const int value = no_delay ? 1 : 0;

	if (!SetSocketOption(mHandle, IPPROTO_TCP, TCP_NODELAY, value))
	{
		return Error(Format("Failed to set TCP_NODELAY on a TCP socket (error {})", GetLastNetError()));
	}

	return {};
}

Result<> NetSocketTCP::SetKeepAlive(bool keep_alive)
{
	if (!IsValid())
	{
		return Error("The socket isn't open");
	}

	const int value = keep_alive ? 1 : 0;

	if (!SetSocketOption(mHandle, SOL_SOCKET, SO_KEEPALIVE, value))
	{
		return Error(Format("Failed to set keepalive on a TCP socket (error {})", GetLastNetError()));
	}

	return {};
}

void NetSocketTCP::ApplyConnectedDefaults()
{
	(void)SetNoDelay(true);
	(void)SetKeepAlive(true);
}

void NetSocketTCP::Shutdown() const
{
	if (mHandle == kInvalidHandle)
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	(void)shutdown(mHandle, SD_BOTH);
	(void)CancelIoEx(reinterpret_cast<HANDLE>(mHandle), nullptr);
#else
	(void)shutdown(mHandle, SHUT_RDWR);
#endif
}

void NetSocketTCP::Close()
{
	if (mHandle == kInvalidHandle)
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	closesocket(mHandle);
#else
	close(mHandle);
#endif

	mHandle = kInvalidHandle;
}

uint16 NetSocketTCP::GetLocalPort() const
{
	if (!IsValid())
	{
		return 0;
	}

	sockaddr_storage address{};

#if CR_PLATFORM_WINDOWS
	int size = sizeof(address);
#else
	socklen_t size = sizeof(address);
#endif

	if (getsockname(mHandle, reinterpret_cast<sockaddr*>(&address), &size) != 0)
	{
		return 0;
	}

	if (address.ss_family == AF_INET6)
	{
		return ntohs(reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port);
	}

	return ntohs(reinterpret_cast<const sockaddr_in*>(&address)->sin_port);
}

} // namespace CR

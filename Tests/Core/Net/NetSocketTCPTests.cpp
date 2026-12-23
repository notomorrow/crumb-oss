// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Containers/Array.hpp>
#include <Core/Net/NetPlatform.hpp>
#include <Core/Net/NetSocketTCP.hpp>

#include <Shared/ReportSkipped.hpp>

#include <atomic>
#include <chrono>
#include <thread>

#if !CR_PLATFORM_WINDOWS
#	include <sys/resource.h>
#endif

using namespace CR;

namespace {

NetAddress LoopbackAddress(uint16 port)
{
	return NetAddress(htonl(INADDR_LOOPBACK), port);
}

ConstByteView BytesOf(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}

} // namespace

TEST_CASE("A TCP listener on loopback accepts a connection and both ends exchange a stream")
{
	NetSocketTCP listener;
	REQUIRE(listener.Listen(0).has_value());
	const uint16 port = listener.GetLocalPort();
	REQUIRE(port != 0);

	Result<bool> idle = listener.WaitReadable(10);
	REQUIRE(idle.has_value());
	CHECK_FALSE(*idle);

	NetSocketTCP client;
	std::thread connector([&client, port] { REQUIRE(client.Connect(LoopbackAddress(port)).has_value()); });

	Result<bool> ready = listener.WaitReadable(5000);
	REQUIRE(ready.has_value());
	REQUIRE(*ready);
	Result<NetSocketTCP> server = listener.Accept();
	REQUIRE(server.has_value());
	connector.join();

	REQUIRE(client.SendAll(BytesOf("hello")).has_value());
	std::byte buffer[16] = {};
	Result<size_t> received = server->Receive(ByteView(buffer, sizeof(buffer)));
	REQUIRE(received.has_value());
	CHECK(StringView(reinterpret_cast<const char*>(buffer), *received) == StringView("hello"));

	Array<std::byte> large;
	large.Resize(4 * 1024 * 1024, std::byte{7});
	std::thread sender([&server, &large] {
		REQUIRE(server->SendAll(ConstByteView(large.Data(), large.Size())).has_value());
		server->Close();
	});

	size_t total = 0;

	for (;;)
	{
		std::byte chunk[65536];
		Result<size_t> part = client.Receive(ByteView(chunk, sizeof(chunk)));
		REQUIRE(part.has_value());

		if (*part == 0)
		{
			break;
		}

		total += *part;
	}

	sender.join();
	CHECK(total == large.Size());
}

TEST_CASE("Connecting to a port nobody listens on fails, and calls on a closed socket fail")
{
	NetSocketTCP listener;
	REQUIRE(listener.Listen(0).has_value());
	const uint16 port = listener.GetLocalPort();
	listener.Close();

	NetSocketTCP client;
	CHECK_FALSE(client.Connect(LoopbackAddress(port)).has_value());
	CHECK_FALSE(client.IsValid());
	CHECK_FALSE(client.SendAll(BytesOf("x")).has_value());
	CHECK_FALSE(client.WaitReadable(0).has_value());
	CHECK(client.GetLocalPort() == 0);
}

namespace {


struct SocketPair
{
	NetSocketTCP Client;
	NetSocketTCP Server;
};

SocketPair MakeConnectedPair()
{
	SocketPair pair;
	NetSocketTCP listener;
	REQUIRE(listener.Listen(0).has_value());
	REQUIRE(pair.Client.Connect(LoopbackAddress(listener.GetLocalPort())).has_value());
	Result<NetSocketTCP> accepted = listener.Accept();
	REQUIRE(accepted.has_value());
	pair.Server = std::move(*accepted);

	return pair;
}

uint64 ElapsedMilliseconds(std::chrono::steady_clock::time_point start)
{
	return static_cast<uint64>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

#if !CR_PLATFORM_WINDOWS

struct HighDescriptorScope
{
	bool bReady = false;
	Array<int> Padding;
	rlimit OldLimit{};

	explicit HighDescriptorScope(int above)
	{
		if (getrlimit(RLIMIT_NOFILE, &OldLimit) != 0)
		{
			return;
		}

		const rlim_t wanted = static_cast<rlim_t>(above + 64);

		if (OldLimit.rlim_cur < wanted)
		{
			if (OldLimit.rlim_max != RLIM_INFINITY && OldLimit.rlim_max < wanted)
			{
				return;
			}

			rlimit raised = OldLimit;
			raised.rlim_cur = wanted;

			if (setrlimit(RLIMIT_NOFILE, &raised) != 0)
			{
				return;
			}
		}

		for (;;)
		{
			const int descriptor = open("/dev/null", O_RDONLY);

			if (descriptor < 0)
			{
				return;
			}

			Padding.PushBack(descriptor);

			if (descriptor >= above)
			{
				break;
			}
		}

		bReady = true;
	}

	~HighDescriptorScope()
	{
		for (const int descriptor : Padding)
		{
			close(descriptor);
		}

		(void)setrlimit(RLIMIT_NOFILE, &OldLimit);
	}
};
#endif

} // namespace

#if !CR_PLATFORM_WINDOWS
TEST_CASE("Waiting works on sockets whose descriptors are numbered above FD_SETSIZE")
{
	HighDescriptorScope high(FD_SETSIZE + 16);

	if (!high.bReady)
	{
		ReportSkipped("the descriptor limit can't be raised above FD_SETSIZE");
		return;
	}

	NetSocketTCP listener;
	REQUIRE(listener.Listen(0).has_value());

	Result<bool> idle = listener.WaitReadable(10);
	REQUIRE(idle.has_value());
	CHECK_FALSE(*idle);

	NetSocketTCP client;
	REQUIRE(client.Connect(LoopbackAddress(listener.GetLocalPort())).has_value());
	Result<bool> pending = listener.WaitReadable(5000);
	REQUIRE(pending.has_value());
	REQUIRE(*pending);
	Result<NetSocketTCP> server = listener.Accept();
	REQUIRE(server.has_value());

	Result<bool> quiet = server->WaitReadable(10);
	REQUIRE(quiet.has_value());
	CHECK_FALSE(*quiet);

	Result<bool> writable = client.WaitWritable(1000);
	REQUIRE(writable.has_value());
	CHECK(*writable);
	REQUIRE(client.SendAll(BytesOf("high")).has_value());

	Result<bool> readable = server->WaitReadable(5000);
	REQUIRE(readable.has_value());
	CHECK(*readable);
	std::byte buffer[8] = {};
	Result<size_t> received = server->Receive(ByteView(buffer, sizeof(buffer)));
	REQUIRE(received.has_value());
	CHECK(*received == 4);
}
#endif

TEST_CASE("A socket stops being writable once a peer that never reads lets the buffers fill")
{
	SocketPair pair = MakeConnectedPair();
	REQUIRE(pair.Server.SetSendTimeout(50).has_value());

	Result<bool> writable = pair.Server.WaitWritable(1000);
	REQUIRE(writable.has_value());
	CHECK(*writable);

	Array<std::byte> block;
	block.Resize(1024 * 1024, std::byte{1});

	for (int32 attempt = 0; attempt < 256; ++attempt)
	{
		if (!pair.Server.SendAll(ConstByteView(block.Data(), block.Size())).has_value())
		{
			break;
		}
	}

	Result<bool> full = pair.Server.WaitWritable(50);
	REQUIRE(full.has_value());
	CHECK_FALSE(*full);
}

TEST_CASE("A large send to a peer that never reads fails within the send timeout")
{
	SocketPair pair = MakeConnectedPair();
	REQUIRE(pair.Server.SetSendTimeout(300).has_value());

	Array<std::byte> large;
	large.Resize(64 * 1024 * 1024, std::byte{3});

	const auto start = std::chrono::steady_clock::now();
	Result<> sent = pair.Server.SendAll(ConstByteView(large.Data(), large.Size()));
	const uint64 elapsed = ElapsedMilliseconds(start);

	REQUIRE_FALSE(sent.has_value());
	CHECK(sent.error().Message().Contains("Timed out"));
	CHECK(elapsed < 5000);
	MESSAGE("A 64 MiB send to a peer that never reads failed after ", elapsed, " ms");
}

TEST_CASE("A receive with nothing arriving fails within the receive timeout")
{
	SocketPair pair = MakeConnectedPair();
	REQUIRE(pair.Client.SetReceiveTimeout(100).has_value());

	std::byte buffer[16] = {};
	const auto start = std::chrono::steady_clock::now();
	Result<size_t> received = pair.Client.Receive(ByteView(buffer, sizeof(buffer)));
	const uint64 elapsed = ElapsedMilliseconds(start);

	REQUIRE_FALSE(received.has_value());
	CHECK(received.error().Message().Contains("Timed out"));
	CHECK(elapsed >= 50);
	CHECK(elapsed < 5000);

	REQUIRE(pair.Client.SetReceiveTimeout(0).has_value());
	REQUIRE(pair.Server.SendAll(BytesOf("later")).has_value());
	Result<size_t> later = pair.Client.Receive(ByteView(buffer, sizeof(buffer)));
	REQUIRE(later.has_value());
	CHECK(*later == 5);
}

TEST_CASE("Shutdown from another thread wakes a thread blocked in Receive")
{
	SocketPair pair = MakeConnectedPair();
	std::atomic<bool> returned = false;
	Result<size_t> received = Error("not run");

	std::thread reader([&] {
		std::byte buffer[16] = {};
		received = pair.Client.Receive(ByteView(buffer, sizeof(buffer)));
		returned.store(true);
	});

	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	CHECK_FALSE(returned.load());

	const auto start = std::chrono::steady_clock::now();
	pair.Client.Shutdown();
	reader.join();

	CHECK(ElapsedMilliseconds(start) < 5000);
	REQUIRE(received.has_value());
	CHECK(*received == 0);
}

TEST_CASE("Shutdown from another thread doesn't fail a wait in progress, and a receive after it ends the stream")
{
	SocketPair pair = MakeConnectedPair();
	Result<bool> waited = Error("not run");

	std::thread waiter([&] {
		waited = pair.Client.WaitReadable(500);
	});

	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	pair.Client.Shutdown();
	waiter.join();

	CHECK(waited.has_value());

	std::byte buffer[16] = {};
	Result<size_t> received = pair.Client.Receive(ByteView(buffer, sizeof(buffer)));
	REQUIRE(received.has_value());
	CHECK(*received == 0);
}

TEST_CASE("Shutdown from another thread wakes a thread blocked in SendAll to a peer that never reads")
{
	SocketPair pair = MakeConnectedPair();
	Array<std::byte> large;
	large.Resize(64 * 1024 * 1024, std::byte{5});
	std::atomic<bool> returned = false;
	Result<> sent = {};

	std::thread writer([&] {
		sent = pair.Server.SendAll(ConstByteView(large.Data(), large.Size()));
		returned.store(true);
	});

	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	CHECK_FALSE(returned.load());

	const auto start = std::chrono::steady_clock::now();
	pair.Server.Shutdown();
	writer.join();

	CHECK(ElapsedMilliseconds(start) < 5000);
	CHECK_FALSE(sent.has_value());
}

TEST_CASE("Sending to a peer that closed fails without raising SIGPIPE")
{
	SocketPair pair = MakeConnectedPair();
	pair.Client.Close();

	Array<std::byte> block;
	block.Resize(64 * 1024, std::byte{9});
	bool failed = false;

	for (int32 attempt = 0; attempt < 64 && !failed; ++attempt)
	{
		failed = !pair.Server.SendAll(ConstByteView(block.Data(), block.Size())).has_value();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	CHECK(failed);
}

TEST_CASE("Connected sockets take the Nagle and keepalive settings, and a closed one refuses them")
{
	SocketPair pair = MakeConnectedPair();
	CHECK(pair.Client.SetNoDelay(false).has_value());
	CHECK(pair.Client.SetNoDelay(true).has_value());
	CHECK(pair.Server.SetKeepAlive(false).has_value());
	CHECK(pair.Server.SetKeepAlive(true).has_value());

	NetSocketTCP closed;
	CHECK_FALSE(closed.SetNoDelay(true).has_value());
	CHECK_FALSE(closed.SetKeepAlive(true).has_value());
	CHECK_FALSE(closed.SetSendTimeout(10).has_value());
	CHECK_FALSE(closed.SetReceiveTimeout(10).has_value());
	CHECK_FALSE(closed.WaitWritable(0).has_value());
	closed.Shutdown();
}

TEST_CASE("Connecting by host name reaches an IPv4 listener")
{
	NetSocketTCP listener;
	REQUIRE(listener.Listen(0).has_value());

	NetSocketTCP by_address;
	REQUIRE(by_address.ConnectToHost("127.0.0.1", listener.GetLocalPort()).has_value());
	Result<NetSocketTCP> first = listener.Accept();
	REQUIRE(first.has_value());

	NetSocketTCP by_name;
	Result<> named = by_name.ConnectToHost("localhost", listener.GetLocalPort());

	if (named.has_value())
	{
		Result<NetSocketTCP> second = listener.Accept();
		REQUIRE(second.has_value());
	}

	NetSocketTCP nowhere;
	CHECK_FALSE(nowhere.ConnectToHost("no-such-host.invalid", listener.GetLocalPort()).has_value());
	CHECK_FALSE(nowhere.IsValid());
}

TEST_CASE("An IPv6 listener on ::1 accepts a connection to ::1 and both ends exchange bytes")
{
	NetSocketTCP listener;

	if (!listener.ListenIPv6(0).has_value())
	{
		ReportSkipped("this machine has no IPv6 loopback");
		return;
	}

	const uint16 port = listener.GetLocalPort();
	REQUIRE(port != 0);

	NetSocketTCP client;
	REQUIRE(client.ConnectToHost("::1", port).has_value());
	Result<bool> ready = listener.WaitReadable(5000);
	REQUIRE(ready.has_value());
	REQUIRE(*ready);
	Result<NetSocketTCP> server = listener.Accept();
	REQUIRE(server.has_value());

	REQUIRE(client.SendAll(BytesOf("six")).has_value());
	std::byte buffer[8] = {};
	Result<size_t> received = server->Receive(ByteView(buffer, sizeof(buffer)));
	REQUIRE(received.has_value());
	CHECK(StringView(reinterpret_cast<const char*>(buffer), *received) == StringView("six"));

	NetSocketTCP v4_client;
	CHECK_FALSE(v4_client.ConnectToHost("127.0.0.1", port).has_value());
}

TEST_CASE("A dual-stack IPv6 listener accepts both IPv6 and IPv4 clients")
{
	NetSocketTCP listener;

	if (!listener.ListenIPv6(0, false).has_value())
	{
		ReportSkipped("this machine can't listen on IPv6 and IPv4 at once");
		return;
	}

	const uint16 port = listener.GetLocalPort();

	for (const char* host : {"::1", "127.0.0.1"})
	{
		NetSocketTCP client;
		REQUIRE(client.ConnectToHost(host, port).has_value());
		Result<NetSocketTCP> server = listener.Accept();
		REQUIRE(server.has_value());
		REQUIRE(server->SendAll(BytesOf("both")).has_value());
		std::byte buffer[8] = {};
		Result<size_t> received = client.Receive(ByteView(buffer, sizeof(buffer)));
		REQUIRE(received.has_value());
		CHECK(*received == 4);
	}
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Net/NetPlatform.hpp>
#include <Core/Net/NetSocketTCP.hpp>
#include <Crumb/Common/Protocol/Message.hpp>
#include <Crumb/Common/Protocol/SessionMessages.hpp>
#include <Crumb/Common/Protocol/SocketFrameStream.hpp>
#include <Shared/SameBytes.hpp>

#include <thread>

using namespace CR;

namespace {


struct LoopbackPair
{
	Optional<SocketFrameStream> Client;
	Optional<SocketFrameStream> Server;
};

LoopbackPair Connect()
{
	LoopbackPair pair;
	NetSocketTCP listener;
	REQUIRE(listener.Listen(0).has_value());
	const uint16 port = listener.GetLocalPort();

	NetSocketTCP client;
	std::thread connector(
		[&client, port] { REQUIRE(client.Connect(NetAddress(htonl(INADDR_LOOPBACK), port)).has_value()); });
	Result<NetSocketTCP> server = listener.Accept();
	connector.join();
	REQUIRE(server.has_value());

	pair.Client.Emplace(std::move(client));
	pair.Server.Emplace(std::move(*server));

	return pair;
}

} // namespace

TEST_CASE("Frames and messages round trip over a real loopback TCP connection")
{
	LoopbackPair pair = Connect();
	SocketFrameStream& client = *pair.Client;
	SocketFrameStream& server = *pair.Server;

	ByteBuffer large(kMaxFramePayload);

	for (size_t index = 0; index < large.Size(); index += 4093)
	{
		large[index] = static_cast<std::byte>(index & 0xFF);
	}

	std::thread server_thread([&server, &large] {
		Result<Frame> hello = ReadFrame(server);
		REQUIRE(hello.has_value());
		Result<HelloRequest> request = DecodeMessage<HelloRequest>(hello->Payload.ToByteView());
		REQUIRE(request.has_value());

		HelloResponse response;
		response.ServerId = UUID(1, 2);
		response.ChunkMaxSize = 4 * 1024 * 1024;
		REQUIRE(SendMessage(server, hello->Header.RequestId, response).has_value());

		Result<Frame> chunk = ReadFrame(server);
		REQUIRE(chunk.has_value());
		CHECK(SameBytes(chunk->Payload.ToByteView(), large.ToByteView()));
		REQUIRE(WriteFrame(server, EMessageType::PutChunks, EFrameFlags::None, chunk->Header.RequestId, {}).has_value());

		REQUIRE(SendError(server, 3, EMessageType::UseWorkspace, EErrorCode::NotFound, "No such workspace")
		            .has_value());
		server.Socket().Close();
	});

	REQUIRE(SendMessage(client, 1, HelloRequest{}).has_value());
	Result<HelloResponse, RemoteError> response = ReceiveMessage<HelloResponse>(client, 1);
	REQUIRE(response.has_value());
	CHECK(response->ServerId == UUID(1, 2));
	CHECK(response->ChunkMaxSize == 4 * 1024 * 1024);

	REQUIRE(WriteFrame(client, EMessageType::PutChunks, EFrameFlags::None, 2, large.ToByteView()).has_value());
	Result<Frame> stored = ReadFrame(client);
	REQUIRE(stored.has_value());
	CHECK(stored->Header.RequestId == 2);

	Result<UseWorkspaceResponse, RemoteError> missing = ReceiveMessage<UseWorkspaceResponse>(client, 3);
	REQUIRE_FALSE(missing.has_value());
	CHECK(missing.error().Code() == EErrorCode::NotFound);
	CHECK(missing.error().Message() == "No such workspace");

	server_thread.join();

	Result<Frame> after_close = ReadFrame(client);
	REQUIRE_FALSE(after_close.has_value());
	CHECK(after_close.error().Message().Contains("closed"));
}

TEST_CASE("A loopback peer that sends an oversized header is refused and one that stops mid-frame fails")
{
	LoopbackPair pair = Connect();
	ByteWriter writer;
	writer.Write(uint32(kMaxFramePayload + 1));
	writer.Write(EMessageType::PutChunks);
	writer.Write(EFrameFlags::None);
	writer.Write(uint64(1));
	REQUIRE(pair.Client->WriteAll(writer.View()).has_value());
	Result<Frame> oversized = ReadFrame(*pair.Server);
	REQUIRE_FALSE(oversized.has_value());
	CHECK(oversized.error().Message().Contains("more than"));

	ByteWriter partial;
	partial.Write(uint32(1000));
	partial.Write(EMessageType::PutChunks);
	partial.Write(EFrameFlags::None);
	partial.Write(uint64(2));
	partial.Write(uint32(0));
	REQUIRE(pair.Client->WriteAll(partial.View()).has_value());
	pair.Client->Socket().Close();
	Result<Frame> truncated = ReadFrame(*pair.Server);
	REQUIRE_FALSE(truncated.has_value());
	CHECK(truncated.error().Message().Contains("closed after 4 of the 1000"));
}

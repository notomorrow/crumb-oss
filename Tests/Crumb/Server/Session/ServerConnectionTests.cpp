// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Time.hpp>
#include <Crumb/Common/Protocol/Frame.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>

using namespace CR;

namespace {


bool ServerStillServes(SessionTestServer& server)
{
	SessionTestClient client;

	if (!client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value())
	{
		return false;
	}

	return client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{}).has_value();
}

} // namespace

TEST_CASE("Garbage bytes close only that connection")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	SessionTestClient bystander;
	REQUIRE(bystander.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());

	SessionTestClient garbage;
	REQUIRE(garbage.Connect(server.Port()).has_value());
	std::byte bytes[64];

	for (size_t index = 0; index < sizeof(bytes); ++index)
	{
		bytes[index] = static_cast<std::byte>(0xA5 ^ index);
	}

	REQUIRE(garbage.SendRaw(ConstByteView(bytes, sizeof(bytes))).has_value());
	CHECK(garbage.WaitClosed(3000));

	CHECK(bystander.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{}).has_value());
	CHECK(ServerStillServes(server));
}

TEST_CASE("An oversized frame, an unknown type and a stray More flag each close the connection")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	SUBCASE("Oversized")
	{
		SessionTestClient client;
		REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
		FrameHeader header;
		header.Size = kMaxFramePayload + 1;
		header.Type = EMessageType::PutChunks;
		header.RequestId = 9;
		std::byte encoded[kFrameHeaderSize];
		EncodeFrameHeader(header, encoded);
		REQUIRE(client.SendRaw(ConstByteView(encoded, sizeof(encoded))).has_value());

		Result<Frame> answer = ReadFrame(client.Stream());
		REQUIRE(answer.has_value());
		CHECK(HasAnyFlag(answer->Header.Flags, EFrameFlags::Error));
		CHECK(client.WaitClosed(3000));
	}

	SUBCASE("Unknown type")
	{
		SessionTestClient client;
		REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
		REQUIRE(WriteFrame(client.Stream(), static_cast<EMessageType>(0x7777), EFrameFlags::None, 5, {}).has_value());
		Result<Frame> answer = ReadFrame(client.Stream());
		REQUIRE(answer.has_value());
		CHECK(answer->Header.RequestId == 5);
		CHECK(HasAnyFlag(answer->Header.Flags, EFrameFlags::Error));
		CHECK(client.WaitClosed(3000));
	}

	SUBCASE("More on a one-frame request")
	{
		SessionTestClient client;
		REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
		ByteWriter writer;
		HasChunksRequest{}.Write(writer);
		REQUIRE(WriteFrame(client.Stream(), EMessageType::HasChunks, EFrameFlags::More, 6, writer.View()).has_value());
		CHECK(client.WaitClosed(3000));
	}

	SUBCASE("A payload that can't be read")
	{
		SessionTestClient client;
		REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
		const std::byte junk[3] = {std::byte{1}, std::byte{2}, std::byte{3}};
		REQUIRE(WriteFrame(client.Stream(), EMessageType::HasChunks, EFrameFlags::None, 7, ConstByteView(junk, 3)).has_value());
		Result<HasChunksResponse, RemoteError> answer = ReceiveMessage<HasChunksResponse>(client.Stream(), 7);
		REQUIRE(!answer.has_value());
		CHECK(answer.error().Code() == EErrorCode::InvalidArgument);
		CHECK(client.WaitClosed(3000));
	}

	SUBCASE("A request the server doesn't serve yet keeps the connection")
	{
		SessionTestClient client;
		REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
		REQUIRE(WriteFrame(client.Stream(), EMessageType::PlanMerge, EFrameFlags::None, 8, {}).has_value());
		Result<Frame, RemoteError> answer = ReceiveResponseFrame(client.Stream(), 8, EMessageType::PlanMerge);
		REQUIRE(!answer.has_value());
		CHECK(answer.error().Code() == EErrorCode::InvalidArgument);
		CHECK(client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{}).has_value());
	}

	CHECK(ServerStillServes(server));
}

TEST_CASE("Stop returns promptly with idle connections open, and twice is harmless")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());

	SessionTestClient clients[4];

	for (SessionTestClient& client : clients)
	{
		REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	}

	SessionTestClient half_frame;
	REQUIRE(half_frame.Connect(server.Port()).has_value());
	const std::byte partial[5] = {};
	REQUIRE(half_frame.SendRaw(ConstByteView(partial, 5)).has_value());

	const uint64 start = NowMilliseconds();
	server.Instance.Stop();
	CHECK(NowMilliseconds() - start < 2000);
	CHECK(server.Instance.GetPort() == 0);
	server.Instance.Stop();

	for (SessionTestClient& client : clients)
	{
		CHECK(client.WaitClosed(2000));
	}
}

TEST_CASE("A connection that idles past the timeout is closed")
{
	SessionTestServer server;
	server.Instance.SetIdleTimeout(300);
	REQUIRE(server.Start().has_value());

	SessionTestClient client;
	REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	CHECK(client.WaitClosed(3000));
	CHECK(ServerStillServes(server));
}

TEST_CASE("A server root is made once, and a server can't start on a folder that isn't one")
{
	TempPath root("SessionRoot", true);
	Result<ServerRootInfo> info = InitServerRoot(root.View(), "boss");
	REQUIRE(info.has_value());
	CHECK(info->AdminName == "boss");
	CHECK(info->AdminToken.Size() == 64);
	CHECK(info->ServerId != UUID::Invalid());
	CHECK(!InitServerRoot(root.View(), "boss").has_value());

	TempPath empty("SessionEmpty", true);
	Server server;
	ServerSettings settings;
	settings.Root = empty.Path();
	CHECK(!server.Start(settings).has_value());
	CHECK(server.GetPort() == 0);
}

TEST_CASE("The admin creates depots and users, and a resend answers what exists")
{
	SessionTestServer server;
	REQUIRE(server.Start(false).has_value());
	SessionTestClient client;
	REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());

	CreateDepotRequest create;
	create.Name = "Game";
	Result<CreateDepotResponse, RemoteError> created = client.Call<CreateDepotResponse>(create);
	REQUIRE(created.has_value());
	CHECK(created->bCreated);
	CHECK(created->MainStreamRoot == "//Game/Main");
	create.Name = "game";
	Result<CreateDepotResponse, RemoteError> resent = client.Call<CreateDepotResponse>(create);
	REQUIRE(resent.has_value());
	CHECK(!resent->bCreated);
	CHECK(resent->Depot == created->Depot);

	CreateUserRequest user;
	user.Name = "carol";
	Result<CreateUserResponse, RemoteError> made = client.Call<CreateUserResponse>(user);
	REQUIRE(made.has_value());
	CHECK(made->bCreated);
	Result<CreateUserResponse, RemoteError> again = client.Call<CreateUserResponse>(user);
	REQUIRE(again.has_value());
	CHECK(!again->bCreated);
	CHECK(again->User == made->User);

	user.Name = "dave";
	user.Password = "hunter2";
	Result<CreateUserResponse, RemoteError> with_password = client.Call<CreateUserResponse>(user);
	REQUIRE(!with_password.has_value());
	CHECK(with_password.error().Code() == EErrorCode::InvalidArgument);
}

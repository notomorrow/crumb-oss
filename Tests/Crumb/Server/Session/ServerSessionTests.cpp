// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Time.hpp>
#include <Crumb/Common/Content/ContentTestData.hpp>
#include <Crumb/Server/Session/ServerRoot.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>
#include <Shared/SameBytes.hpp>

#include <atomic>
#include <thread>

using namespace CR;

namespace {


template <typename T>
EErrorCode CodeOf(const Result<T, RemoteError>& result)
{
	return result.has_value() ? EErrorCode::None : result.error().Code();
}

Array<String> Paths(std::initializer_list<const char*> paths)
{
	Array<String> out;

	for (const char* path : paths)
	{
		out.PushBack(String(path));
	}

	return out;
}


struct BoundFixture
{
	SessionTestServer Server;
	SessionTestClient Client;

	Result<> SetUp()
	{
		CR_TRY(Server.Start());
		CR_TRY(Client.ConnectAndLogin(Server.Port(), Server.Info.AdminToken.View()));
		CR_TRY(Client.CreateWorkspace("ws1"));
		CR_TRY(Client.UseWorkspace("ws1"));

		return {};
	}
};

} // namespace

TEST_CASE("Hello agrees a version and hands out the server id and chunker settings")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient client;
	REQUIRE(client.Connect(server.Port()).has_value());

	Result<HelloResponse, RemoteError> hello = client.Hello();
	REQUIRE(hello.has_value());
	CHECK(hello->ServerId == server.Info.ServerId);
	CHECK(hello->ProtocolVersion == kProtocolVersion);
	CHECK(hello->ChunkAverageSize == ChunkerSettings{}.AverageSize);
	CHECK(hello->ChunkGearSeed == ChunkerSettings{}.GearSeed);

	CHECK(CodeOf(client.Hello()) == EErrorCode::InvalidArgument);
}

TEST_CASE("A Hello with no version in common is refused and the connection closed")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient client;
	REQUIRE(client.Connect(server.Port()).has_value());

	Result<HelloResponse, RemoteError> hello = client.Hello(kProtocolVersion + 10, kProtocolVersion + 5);
	REQUIRE(!hello.has_value());
	CHECK(hello.error().Code() == EErrorCode::ProtocolVersion);
	CHECK(client.WaitClosed(2000));
}

TEST_CASE("Requests before Hello, before a login and before UseWorkspace are refused with their codes")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient client;
	REQUIRE(client.Connect(server.Port()).has_value());

	CHECK(CodeOf(client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{})) == EErrorCode::Unauthenticated);
	CHECK(CodeOf(client.Login(server.Info.AdminToken.View())) == EErrorCode::InvalidArgument);
	REQUIRE(client.Hello().has_value());
	CHECK(CodeOf(client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{})) == EErrorCode::Unauthenticated);
	CHECK(CodeOf(client.UseWorkspace("ws1")) == EErrorCode::Unauthenticated);
	CHECK(CodeOf(client.Call<HasChunksResponse>(HasChunksRequest{})) == EErrorCode::Unauthenticated);

	REQUIRE(client.Login(server.Info.AdminToken.View()).has_value());
	const Array<String> one_path = Paths({"a.txt"});
	CHECK(CodeOf(client.OpenForAdd(one_path)) == EErrorCode::NoWorkspace);
	CHECK(CodeOf(client.CommitSubmit(UUID())) == EErrorCode::NoWorkspace);

	{
		Array<SessionTestContent> contents;
		Array<String> paths;
		Array<const SessionTestContent*> pointers;

		for (uint32 index = 0; index < 600; ++index)
		{
			paths.PushBack(Format("file{}.txt", index));
			contents.PushBack(MakeSessionContent(SessionTextBytes(Format("content {}", index).View())));
		}

		for (const SessionTestContent& content : contents)
		{
			pointers.PushBack(&content);
		}

		const SubmitPlan plan = MakeSessionAddPlan(paths, pointers, "many frames");
		CHECK(CodeOf(client.BeginSubmit(plan)) == EErrorCode::NoWorkspace);
	}

	CHECK(client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{}).has_value());
}

TEST_CASE("A bad token and a password login are refused as Unauthenticated")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient client;
	REQUIRE(client.Connect(server.Port()).has_value());
	REQUIRE(client.Hello().has_value());

	CHECK(CodeOf(client.Login("0000000000000000000000000000000000000000000000000000000000000000")) == EErrorCode::Unauthenticated);
	CHECK(CodeOf(client.Login("not a token")) == EErrorCode::Unauthenticated);

	LoginRequest password;
	password.Method = ELoginMethod::Password;
	password.UserName = "admin";
	password.Password = "secret";
	Result<LoginResponse, RemoteError> refused = client.Call<LoginResponse>(password);
	REQUIRE(!refused.has_value());
	CHECK(refused.error().Code() == EErrorCode::Unauthenticated);
	CHECK(refused.error().Message().Contains("token"));

	Result<LoginResponse, RemoteError> login = client.Login(server.Info.AdminToken.View());
	REQUIRE(login.has_value());
	CHECK(login->UserName == "admin");
}

TEST_CASE("Workspaces are created, resent, listed, bound and deleted")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient client;
	REQUIRE(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());

	Result<CreateWorkspaceResponse, RemoteError> created = client.CreateWorkspace("ws1");
	REQUIRE(created.has_value());
	CHECK(created->bCreated);
	CHECK(created->Workspace.Spec.Stream == "//Game/Main");
	CHECK(created->Workspace.OwnerName == "admin");

	Result<CreateWorkspaceResponse, RemoteError> resent = client.CreateWorkspace("ws1");
	REQUIRE(resent.has_value());
	CHECK(!resent->bCreated);
	CHECK(resent->Workspace.Workspace == created->Workspace.Workspace);

	CreateWorkspaceRequest different;
	different.Workspace = created->Workspace.Spec;
	different.Workspace.Host = "elsewhere";
	CHECK(CodeOf(client.Call<CreateWorkspaceResponse>(different)) == EErrorCode::AlreadyExists);
	CHECK(CodeOf(client.CreateWorkspace("ws2", "//Nope/Main")) == EErrorCode::NotFound);

	for (uint32 index = 0; index < 20; ++index)
	{
		REQUIRE(client.CreateWorkspace(Format("extra{:02}", index).View()).has_value());
	}

	Result<Array<ListWorkspacesResponse>, RemoteError> listed = client.CallStream<ListWorkspacesResponse>(ListWorkspacesRequest{});
	REQUIRE(listed.has_value());
	CHECK(listed->Size() > 1);
	size_t total = 0;

	for (const ListWorkspacesResponse& frame : *listed)
	{
		CHECK(frame.Workspaces.Size() <= kMaxWorkspaceRecordsPerFrame);
		total += frame.Workspaces.Size();
	}

	CHECK(total == 21);

	ListWorkspacesRequest by_owner;
	by_owner.OwnerName = "nobody";
	Result<Array<ListWorkspacesResponse>, RemoteError> none = client.CallStream<ListWorkspacesResponse>(by_owner);
	REQUIRE(none.has_value());
	REQUIRE(none->Size() == 1);
	CHECK((*none)[0].Workspaces.IsEmpty());

	Result<UseWorkspaceResponse, RemoteError> bound = client.UseWorkspace("ws1");
	REQUIRE(bound.has_value());
	CHECK(bound->StreamRoot == "//Game/Main");
	CHECK(CodeOf(client.UseWorkspace("missing")) == EErrorCode::NotFound);

	DeleteWorkspaceRequest remove;
	remove.Name = "ws1";
	Result<DeleteWorkspaceResponse, RemoteError> deleted = client.Call<DeleteWorkspaceResponse>(remove);
	REQUIRE(deleted.has_value());
	CHECK(deleted->bDeleted);
	Result<DeleteWorkspaceResponse, RemoteError> again = client.Call<DeleteWorkspaceResponse>(remove);
	REQUIRE(again.has_value());
	CHECK(!again->bDeleted);
	const Array<String> one_path = Paths({"a.txt"});
	CHECK(CodeOf(client.OpenForAdd(one_path)) == EErrorCode::NoWorkspace);
}

TEST_CASE("A workspace belongs to its owner")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient admin;
	REQUIRE(admin.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()).has_value());
	REQUIRE(admin.CreateWorkspace("ws1").has_value());

	Depot depot;
	REQUIRE(depot.Open(server.Root.View()).has_value());
	REQUIRE(depot.CreateUser("bob", "").has_value());
	Result<String> bob_token = IssueUserToken(depot, "bob");
	REQUIRE(bob_token.has_value());

	SessionTestClient bob;
	REQUIRE(bob.ConnectAndLogin(server.Port(), bob_token->View()).has_value());
	CHECK(CodeOf(bob.UseWorkspace("ws1")) == EErrorCode::PermissionDenied);

	DeleteWorkspaceRequest remove;
	remove.Name = "ws1";
	CHECK(CodeOf(bob.Call<DeleteWorkspaceResponse>(remove)) == EErrorCode::PermissionDenied);

	CreateDepotRequest create_depot;
	create_depot.Name = "Tools";
	CHECK(CodeOf(bob.Call<CreateDepotResponse>(create_depot)) == EErrorCode::PermissionDenied);
	depot.Close();
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Crumb/Common/Depot/Permissions.hpp>
#include <Crumb/Common/Protocol/PancakeMessages.hpp>
#include <Crumb/Server/Session/SessionTestClient.hpp>

using namespace CR;

namespace {

template <typename T>
EErrorCode CodeOf(const Result<T, RemoteError>& result)
{
	return result.has_value() ? EErrorCode::None : result.error().Code();
}

Result<ChangeId, RemoteError> SubmitText(SessionTestClient& client, StringView path, StringView text)
{
	const SessionTestContent content = MakeSessionContent(SessionTextBytes(text));
	const SessionTestContent* contents[] = {&content};
	const String paths[] = {String(path)};
	CR_TRY_ASSIGN(const CommitSubmitResponse committed, client.SubmitFiles(paths, contents, "Adds a file"));

	return committed.Change;
}

Result<CreateStackResponse, RemoteError> CreateStack(SessionTestClient& client, StringView name, StringView stream = "//Game/Main")
{
	CreateStackRequest request;
	request.Name = name;
	request.Stream = stream;

	return client.Call<CreateStackResponse>(request);
}

Result<PublishPancakeResponse, RemoteError> Publish(
	SessionTestClient& client,
	StringView stack,
	StringView version,
	ChangeId change,
	StringView notes = "Notes")
{
	PublishPancakeRequest request;
	request.Stack = stack;
	request.Version = version;
	request.Change = change;
	request.Notes = notes;

	return client.Call<PublishPancakeResponse>(request);
}

Result<PancakeRecord, RemoteError> Get(SessionTestClient& client, StringView stack, StringView version = {})
{
	GetPancakeRequest request;
	request.Stack = stack;
	request.Version = version;
	CR_TRY_ASSIGN(GetPancakeResponse response, client.Call<GetPancakeResponse>(request));

	return std::move(response.Pancake);
}

Result<PancakeRecord, RemoteError> Withdraw(SessionTestClient& client, StringView stack, StringView version, bool withdrawn = true)
{
	WithdrawPancakeRequest request;
	request.Stack = stack;
	request.Version = version;
	request.bWithdrawn = withdrawn;
	CR_TRY_ASSIGN(WithdrawPancakeResponse response, client.Call<WithdrawPancakeResponse>(request));

	return std::move(response.Pancake);
}

Result<Array<PancakeRecord>, RemoteError> List(SessionTestClient& client, const ListPancakesRequest& request, size_t* out_frames = nullptr)
{
	CR_TRY_ASSIGN(const Array<ListPancakesResponse> frames, client.CallStream<ListPancakesResponse>(request));
	Array<PancakeRecord> pancakes;

	for (const ListPancakesResponse& frame : frames)
	{
		for (const PancakeRecord& pancake : frame.Pancakes)
		{
			pancakes.PushBack(pancake);
		}
	}

	if (out_frames != nullptr)
	{
		*out_frames = frames.Size();
	}

	return pancakes;
}

Result<> ApplyPermissions(const SessionTestServer& server, const PermissionsTable& table)
{
	Depot depot;
	CR_TRY(depot.Open(server.Root.Path(), 1));
	DepotResult<> set = depot.SetPermissions(table);

	if (!set.has_value())
	{
		return Error(std::move(set.error()));
	}

	return {};
}

Result<> LogInAdmin(const SessionTestServer& server, SessionTestClient& client)
{
	CR_TRY(client.ConnectAndLogin(server.Port(), server.Info.AdminToken.View()));
	CR_TRY(client.CreateWorkspace("admin-pc"));
	CR_TRY(client.UseWorkspace("admin-pc"));

	return {};
}

} // namespace

TEST_CASE("ServerPancake: the top of a stack is its newest pancake that isn't withdrawn")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient admin;
	REQUIRE(LogInAdmin(server, admin).has_value());

	const Result<CreateStackResponse, RemoteError> created = CreateStack(admin, "game");
	REQUIRE(created.has_value());
	CHECK(created->bCreated);
	CHECK(created->Stack.Stream == "//Game/Main");
	CHECK(created->Stack.TopVersion.IsEmpty());
	CHECK(CodeOf(Get(admin, "game")) == EErrorCode::NotFound);
	CHECK(CodeOf(Publish(admin, "game", "1.0", ChangeId(1))) == EErrorCode::NotFound);

	REQUIRE(SubmitText(admin, "A.txt", "a").has_value());
	REQUIRE(SubmitText(admin, "B.txt", "b").has_value());

	const Result<PublishPancakeResponse, RemoteError> first = Publish(admin, "game", "1.0", ChangeId(1), "First\n\nMore");
	REQUIRE(first.has_value());
	CHECK(first->bPublished);
	CHECK(first->Pancake.Number == 1);
	CHECK(first->Pancake.Change == ChangeId(1));
	CHECK(first->Pancake.UserName == "admin");
	CHECK(first->Pancake.Notes == "First\n\nMore");
	CHECK(first->Pancake.Time > 0);

	const Result<PublishPancakeResponse, RemoteError> second = Publish(admin, "GAME", "1.1", ChangeId(2));
	REQUIRE(second.has_value());
	CHECK(second->Pancake.Number == 2);
	CHECK(second->Pancake.Stack == "game");

	Result<PancakeRecord, RemoteError> top = Get(admin, "game");
	REQUIRE(top.has_value());
	CHECK(top->Version == "1.1");

	const Result<PancakeRecord, RemoteError> withdrawn = Withdraw(admin, "game", "1.1");
	REQUIRE(withdrawn.has_value());
	CHECK(withdrawn->bWithdrawn);
	REQUIRE(Withdraw(admin, "game", "1.1").has_value());
	top = Get(admin, "game");
	REQUIRE(top.has_value());
	CHECK(top->Version == "1.0");

	const Result<PancakeRecord, RemoteError> named = Get(admin, "game", "1.1");
	REQUIRE(named.has_value());
	CHECK(named->bWithdrawn);

	const Result<Array<ListStacksResponse>, RemoteError> stacks = admin.CallStream<ListStacksResponse>(ListStacksRequest{});
	REQUIRE(stacks.has_value());
	REQUIRE(stacks->Size() == 1);
	REQUIRE((*stacks)[0].Stacks.Size() == 1);
	CHECK((*stacks)[0].Stacks[0].TopVersion == "1.0");
	CHECK((*stacks)[0].Stacks[0].TopChange == ChangeId(1));

	REQUIRE(Withdraw(admin, "game", "1.1", false).has_value());
	top = Get(admin, "game");
	REQUIRE(top.has_value());
	CHECK(top->Version == "1.1");

	CHECK(CodeOf(Withdraw(admin, "game", "9.9")) == EErrorCode::NotFound);
	CHECK(CodeOf(Get(admin, "game", "9.9")) == EErrorCode::NotFound);
	CHECK(CodeOf(Get(admin, "other")) == EErrorCode::NotFound);
}

TEST_CASE("ServerPancake: creating a stack and publishing a version are safe to resend")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient admin;
	REQUIRE(LogInAdmin(server, admin).has_value());
	REQUIRE(SubmitText(admin, "A.txt", "a").has_value());
	REQUIRE(SubmitText(admin, "B.txt", "b").has_value());

	{
		Depot depot;
		REQUIRE(depot.Open(server.Root.Path(), 1).has_value());
		REQUIRE(depot.CreateDepot("Other").has_value());
	}

	REQUIRE(CreateStack(admin, "game").has_value());
	const Result<CreateStackResponse, RemoteError> again = CreateStack(admin, "Game", "//game/main");
	REQUIRE(again.has_value());
	CHECK_FALSE(again->bCreated);
	CHECK(again->Stack.Name == "game");
	CHECK(CodeOf(CreateStack(admin, "game", "//Other/Main")) == EErrorCode::AlreadyExists);
	CHECK(CodeOf(CreateStack(admin, "lost", "//Game/Nowhere")) == EErrorCode::NotFound);

	REQUIRE(Publish(admin, "game", "1.0-RC", ChangeId(1), "First").has_value());
	Result<PublishPancakeResponse, RemoteError> resent = Publish(admin, "game", "1.0-rc", ChangeId(1), "First");
	REQUIRE(resent.has_value());
	CHECK_FALSE(resent->bPublished);
	CHECK(resent->Pancake.Number == 1);
	CHECK(resent->Pancake.Version == "1.0-RC");
	CHECK(CodeOf(Publish(admin, "game", "1.0-RC", ChangeId(2))) == EErrorCode::AlreadyExists);

	resent = Publish(admin, "game", "1.0-RC", ChangeId(1), "");
	REQUIRE(resent.has_value());
	CHECK(resent->Pancake.Notes == "First");

	resent = Publish(admin, "game", "1.0-RC", ChangeId(1), "Better words");
	REQUIRE(resent.has_value());
	CHECK_FALSE(resent->bPublished);
	const Result<PancakeRecord, RemoteError> stored = Get(admin, "game");
	REQUIRE(stored.has_value());
	CHECK(stored->Notes == "Better words");

	CHECK(CodeOf(Publish(admin, "game", "2.0", ChangeId(0))) == EErrorCode::NotFound);
	CHECK(CodeOf(Publish(admin, "game", "2.0", ChangeId(3))) == EErrorCode::NotFound);

	REQUIRE(CreateStack(admin, "other", "//Other/Main").has_value());
	CHECK(CodeOf(Publish(admin, "other", "1.0", ChangeId(2))) == EErrorCode::InvalidArgument);
}

TEST_CASE("ServerPancake: pancakes list newest first, a frame at a time")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	SessionTestClient admin;
	REQUIRE(LogInAdmin(server, admin).has_value());
	REQUIRE(SubmitText(admin, "A.txt", "a").has_value());
	REQUIRE(CreateStack(admin, "game").has_value());

	ListPancakesRequest list;
	list.Stack = "game";
	Result<Array<PancakeRecord>, RemoteError> listed = List(admin, list);
	REQUIRE(listed.has_value());
	CHECK(listed->IsEmpty());

	constexpr uint32 kCount = 2 * kMaxPancakeRecordsPerFrame + 3;

	for (uint32 index = 1; index <= kCount; ++index)
	{
		REQUIRE(Publish(admin, "game", Format("1.{}", index).View(), ChangeId(1), "Long notes").has_value());
	}

	REQUIRE(Withdraw(admin, "game", "1.2").has_value());

	size_t frames = 0;
	listed = List(admin, list, &frames);
	REQUIRE(listed.has_value());
	CHECK(frames == 3);
	REQUIRE(listed->Size() == kCount - 1);
	CHECK((*listed)[0].Number == kCount);
	CHECK(listed->Back().Number == 1);

	list.bIncludeWithdrawn = true;
	list.NotesLimit = 4;
	listed = List(admin, list);
	REQUIRE(listed.has_value());
	REQUIRE(listed->Size() == kCount);
	CHECK((*listed)[kCount - 2].bWithdrawn);
	CHECK((*listed)[0].Notes == "Long");

	list.MaxPancakes = kMaxPancakeRecordsPerFrame + 1;
	listed = List(admin, list);
	REQUIRE(listed.has_value());
	REQUIRE(listed->Size() == list.MaxPancakes);
	CHECK(listed->Back().Number == kCount - kMaxPancakeRecordsPerFrame);

	list.MaxPancakes = kMaxPancakeRecordsPerFrame;
	listed = List(admin, list);
	REQUIRE(listed.has_value());
	CHECK(listed->Size() == kMaxPancakeRecordsPerFrame);
}

TEST_CASE("ServerPancake: reading needs Read on the stack's stream, and publishing Write")
{
	SessionTestServer server;
	REQUIRE(server.Start().has_value());
	const Result<String> bob_token = server.AddUser("bob");
	const Result<String> eve_token = server.AddUser("eve");
	const Result<String> dan_token = server.AddUser("dan");
	REQUIRE(bob_token.has_value());
	REQUIRE(eve_token.has_value());
	REQUIRE(dan_token.has_value());

	SessionTestClient admin;
	REQUIRE(LogInAdmin(server, admin).has_value());
	REQUIRE(SubmitText(admin, "A.txt", "a").has_value());
	REQUIRE(CreateStack(admin, "game").has_value());
	REQUIRE(Publish(admin, "game", "1.0", ChangeId(1)).has_value());

	PermissionsTable permissions;
	REQUIRE(permissions.AddRow("admin", false, EPermissionLevel::Admin, "//...").has_value());
	REQUIRE(permissions.AddRow("bob", false, EPermissionLevel::Read, "//Game/Main/...").has_value());
	REQUIRE(permissions.AddRow("dan", false, EPermissionLevel::Read, "//Game/Main/...").has_value());
	REQUIRE(permissions.AddRow("dan", false, EPermissionLevel::Write, "//Game/Main/Docs/...").has_value());
	REQUIRE(ApplyPermissions(server, permissions).has_value());

	SessionTestClient bob;
	REQUIRE(bob.ConnectAndLogin(server.Port(), bob_token->View()).has_value());
	CHECK(Get(bob, "game").has_value());
	CHECK(CodeOf(Publish(bob, "game", "2.0", ChangeId(1))) == EErrorCode::PermissionDenied);
	CHECK(CodeOf(Withdraw(bob, "game", "1.0")) == EErrorCode::PermissionDenied);
	CHECK(CodeOf(CreateStack(bob, "mine")) == EErrorCode::PermissionDenied);

	SessionTestClient dan;
	REQUIRE(dan.ConnectAndLogin(server.Port(), dan_token->View()).has_value());
	CHECK(CodeOf(Publish(dan, "game", "2.0", ChangeId(1))) == EErrorCode::PermissionDenied);

	SessionTestClient eve;
	REQUIRE(eve.ConnectAndLogin(server.Port(), eve_token->View()).has_value());
	CHECK(CodeOf(Get(eve, "game")) == EErrorCode::NotFound);
	CHECK(CodeOf(Publish(eve, "game", "2.0", ChangeId(1))) == EErrorCode::NotFound);
	CHECK(CodeOf(Withdraw(eve, "game", "1.0")) == EErrorCode::NotFound);
	ListPancakesRequest list;
	list.Stack = "game";
	CHECK(CodeOf(List(eve, list)) == EErrorCode::NotFound);

	const Result<PancakeRecord, RemoteError> hidden = Get(eve, "game");
	const Result<PancakeRecord, RemoteError> missing = Get(eve, "game2");
	REQUIRE_FALSE(hidden.has_value());
	REQUIRE_FALSE(missing.has_value());
	CHECK(hidden.error().Message() == "There is no stack game");
	CHECK(missing.error().Message() == "There is no stack game2");

	const Result<Array<ListStacksResponse>, RemoteError> stacks = eve.CallStream<ListStacksResponse>(ListStacksRequest{});
	REQUIRE(stacks.has_value());
	REQUIRE(stacks->Size() == 1);
	CHECK((*stacks)[0].Stacks.IsEmpty());
}

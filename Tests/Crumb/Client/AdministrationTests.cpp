// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include "ClientTestSupport.hpp"
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/Administration.hpp>
#include <Crumb/Client/Credentials.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/ManageWorkspaces.hpp>
#include <Crumb/Client/ServerInfo.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/SubmitChange.hpp>
#include <Crumb/Client/SyncFiles.hpp>

using namespace CR;

namespace {


const WorkspaceRecord* FindListed(const Array<WorkspaceRecord>& workspaces, StringView name)
{
	for (const WorkspaceRecord& record : workspaces)
	{
		if (record.Spec.Name.View() == name)
		{
			return &record;
		}
	}

	return nullptr;
}

} // namespace

TEST_CASE("Server info names the user, the latest change and every stream grouped by depot")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	ClientResult<Connection> connection = server.Connect();
	REQUIRE(connection.has_value());
	ClientResult<CreateDepotResult> tools = CreateDepot(*connection, "Tools");
	REQUIRE(tools.has_value());
	CHECK(tools->bCreated);
	CHECK(tools->MainStreamRoot.View() == "//Tools/Main");

	ClientResult<CreateDepotResult> again = CreateDepot(*connection, "tools");
	REQUIRE(again.has_value());
	CHECK(!again->bCreated);
	CHECK(again->Depot == tools->Depot);

	ClientResult<ServerInfo> info = GetServerInfo(*connection);
	REQUIRE(info.has_value());
	CHECK(info->ServerId == connection->GetServerId());
	CHECK(info->ProtocolVersion == connection->GetProtocolVersion());
	CHECK(info->UserName.View() == connection->GetUserName());
	CHECK(info->WorkspaceName.IsEmpty());
	CHECK(info->LatestChange == ChangeId(0));
	CHECK(!info->CrumbVersion.IsEmpty());
	REQUIRE(info->Depots.Size() == 2);
	CHECK(info->Depots[0].Name.View() == "Game");
	REQUIRE(info->Depots[0].Streams.Size() == 1);
	CHECK(info->Depots[0].Streams[0].View() == kTestStream);
	CHECK(info->Depots[1].Name.View() == "Tools");
	CHECK(info->Streams.Size() == 2);
}

TEST_CASE("Streams group by depot and roots that aren't streams are left out")
{
	Array<String> roots;
	roots.PushBack(String("//Game/Main"));
	roots.PushBack(String("//Game/Dev"));
	roots.PushBack(String("not a stream"));
	roots.PushBack(String("//Tools/Main"));
	const Array<DepotStreams> depots = GroupStreamsByDepot(Span<const String>(roots.Data(), roots.Size()));
	REQUIRE(depots.Size() == 2);
	CHECK(depots[0].Name.View() == "Game");
	CHECK(depots[0].Streams.Size() == 2);
	CHECK(depots[1].Name.View() == "Tools");
	CHECK(depots[1].Streams.Size() == 1);
}

TEST_CASE("Workspaces are listed by owner and stream and deleted, a busy one only when forced")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace busy = CreateTestWorkspace(server, "busy", server.Sub("Busy").View());
	TestWorkspace idle = CreateTestWorkspace(server, "idle", server.Sub("Idle").View());
	ClientResult<Connection> connection = server.Connect();
	REQUIRE(connection.has_value());

	ClientResult<Array<WorkspaceRecord>> all = ListWorkspaces(*connection, connection->GetUserName(), {});
	REQUIRE(all.has_value());
	REQUIRE(all->Size() == 2);
	const WorkspaceRecord* listed = FindListed(*all, "busy");
	REQUIRE(listed != nullptr);
	CHECK(listed->Spec.Stream.View() == kTestStream);
	CHECK(listed->Spec.Root.View() == server.Sub("Busy").View());
	CHECK(listed->OwnerName.View() == connection->GetUserName());

	ClientResult<Array<WorkspaceRecord>> elsewhere = ListWorkspaces(*connection, {}, "//Game/Other");
	REQUIRE(elsewhere.has_value());
	CHECK(elsewhere->IsEmpty());

	WriteTestText(JoinPath(busy.Local.GetRoot(), "Opened.txt").View(), "opened\n");
	const Array<String> paths{String("Opened.txt")};
	AddFilesOptions add;
	add.Paths = Span<const String>(paths.Data(), paths.Size());
	add.CurrentFolder = busy.Local.GetRoot();
	REQUIRE(AddFiles(busy.Local, busy.Session, add).has_value());

	ClientResult<DeleteWorkspaceResult> refused = DeleteWorkspace(*connection, "busy", false);
	REQUIRE(!refused.has_value());
	CHECK(HasErrorCode(refused.error(), EErrorCode::InUse));

	ClientResult<DeleteWorkspaceResult> forced = DeleteWorkspace(*connection, "busy", true);
	REQUIRE(forced.has_value());
	CHECK(forced->bDeleted);
	CHECK(forced->RevertedCount == 1);

	ClientResult<DeleteWorkspaceResult> deleted = DeleteWorkspace(*connection, "idle", false);
	REQUIRE(deleted.has_value());
	CHECK(deleted->bDeleted);

	ClientResult<DeleteWorkspaceResult> gone = DeleteWorkspace(*connection, "idle", false);
	REQUIRE(gone.has_value());
	CHECK(!gone->bDeleted);
	CHECK(FolderExists(idle.Local.GetRoot()));

	ClientResult<Array<WorkspaceRecord>> after = ListWorkspaces(*connection, {}, {});
	REQUIRE(after.has_value());
	CHECK(after->IsEmpty());
}

TEST_CASE("A user who isn't an administrator is refused depots and users, and the admin makes users")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	ClientResult<Connection> admin = server.Connect();
	REQUIRE(admin.has_value());
	ClientResult<CreateUserResult> bob = CreateUser(*admin, "bob");
	REQUIRE(bob.has_value());
	CHECK(bob->bCreated);

	ClientResult<CreateUserResult> again = CreateUser(*admin, "bob");
	REQUIRE(again.has_value());
	CHECK(!again->bCreated);
	CHECK(again->User == bob->User);

	const String token = server.IssueUserToken("bob");
	ClientResult<Connection> as_bob = Connection::Open(server.GetAddress(), token.View());
	REQUIRE(as_bob.has_value());
	CHECK(as_bob->GetUserName() == "bob");

	ClientResult<CreateDepotResult> depot = CreateDepot(*as_bob, "Mine");
	REQUIRE(!depot.has_value());
	CHECK(HasErrorCode(depot.error(), EErrorCode::PermissionDenied));

	ClientResult<CreateUserResult> user = CreateUser(*as_bob, "carol");
	REQUIRE(!user.has_value());
	CHECK(HasErrorCode(user.error(), EErrorCode::PermissionDenied));
	CHECK(as_bob->IsOpen());
}

TEST_CASE("Logout drops the stored token and says whether there was one")
{
	TempPath folder("ClientLogout", true);
	const String path = folder.Sub("Credentials.txt");
	Credentials credentials;
	credentials.SetToken("127.0.0.1:2786", "0123456789abcdef0123456789abcdef");
	credentials.SetToken("build:2786", "fedcba9876543210fedcba9876543210");
	REQUIRE(credentials.Save(path.View()).has_value());

	ClientResult<bool> dropped = Logout("127.0.0.1:2786", path.View());
	REQUIRE(dropped.has_value());
	CHECK(*dropped);

	ClientResult<bool> twice = Logout("127.0.0.1:2786", path.View());
	REQUIRE(twice.has_value());
	CHECK(!*twice);

	Result<Credentials> loaded = Credentials::Load(path.View());
	REQUIRE(loaded.has_value());
	CHECK(!loaded->FindToken("127.0.0.1:2786").HasValue());
	CHECK(loaded->FindToken("build:2786").HasValue());
}

TEST_CASE("Status reports unchanged files when asked")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace workspace = CreateTestWorkspace(server, "status", server.Sub("Status").View());
	WriteTestText(JoinPath(workspace.Local.GetRoot(), "Kept.txt").View(), "kept\n");
	const Array<String> paths{String("Kept.txt")};
	AddFilesOptions add;
	add.Paths = Span<const String>(paths.Data(), paths.Size());
	add.CurrentFolder = workspace.Local.GetRoot();
	REQUIRE(AddFiles(workspace.Local, workspace.Session, add).has_value());
	SubmitOptions submit;
	submit.Description = "Kept";
	REQUIRE(SubmitChange(workspace.Local, workspace.Session, submit).has_value());

	StatusOptions hidden;
	ClientResult<WorkspaceScan> without = GetStatus(workspace.Local, &workspace.Session, hidden);
	REQUIRE(without.has_value());
	CHECK(without->Files.IsEmpty());

	StatusOptions shown;
	shown.bIncludeUnchanged = true;
	ClientResult<WorkspaceScan> with = GetStatus(workspace.Local, &workspace.Session, shown);
	REQUIRE(with.has_value());
	REQUIRE(with->Files.Size() == 1);
	CHECK(with->Files[0].State == EWorkspaceFileState::Unchanged);
}

TEST_CASE("A sync stopped between files keeps what it placed and a second sync finishes")
{
	TestServer server;

	if (!server.Start())
	{
		return;
	}

	TestWorkspace first = CreateTestWorkspace(server, "first", server.Sub("First").View());
	Array<String> paths;

	for (uint32 index = 0; index < 6; ++index)
	{
		paths.PushBack(Format("Files/File{}.bin", index));
		WriteTestBytes(JoinPath(first.Local.GetRoot(), paths.Back().View()).View(), MakeNoiseBytes(64 * kKiB, index + 1).ToByteView());
	}

	AddFilesOptions add;
	add.Paths = Span<const String>(paths.Data(), paths.Size());
	add.CurrentFolder = first.Local.GetRoot();
	REQUIRE(AddFiles(first.Local, first.Session, add).has_value());
	SubmitOptions submit;
	submit.Description = "Six files";
	REQUIRE(SubmitChange(first.Local, first.Session, submit).has_value());

	TestWorkspace second = CreateTestWorkspace(server, "second", server.Sub("Second").View());
	size_t calls = 0;
	size_t total = 0;
	SyncOptions stopped;
	stopped.Transfer.MaxConnections = 1;
	stopped.OnFilePlaced = [&](size_t placed, size_t count) -> Result<> {
		++calls;
		total = count;

		if (placed == 2)
		{
			return CR_MAKE_ERROR("Cancelled");
		}

		return {};
	};
	ClientResult<SyncFilesResult> interrupted = SyncFiles(second.Local, second.Session, nullptr, stopped);
	REQUIRE(!interrupted.has_value());
	CHECK(calls == 2);
	CHECK(total == 6);
	const Result<uint64> kept = second.Local.GetHaveList().Count();
	REQUIRE(kept.has_value());
	CHECK(*kept >= 2);
	CHECK(*kept < 6);
	const Result<ChangeId> base = second.Local.GetHaveList().GetBaseChange();
	REQUIRE(base.has_value());
	CHECK(*base == ChangeId(0));

	SyncOptions again;
	ClientResult<SyncFilesResult> finished = SyncFiles(second.Local, second.Session, nullptr, again);
	REQUIRE(finished.has_value());
	CHECK(finished->bMovedBaseChange);
	const Result<uint64> all = second.Local.GetHaveList().Count();
	REQUIRE(all.has_value());
	CHECK(*all == 6);

	for (const String& path : paths)
	{
		CHECK(HaveSameBytes(ReadTestBytes(JoinPath(first.Local.GetRoot(), path.View()).View()), ReadTestBytes(JoinPath(second.Local.GetRoot(), path.View()).View())));
	}
}

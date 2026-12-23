// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Common/Database/DatabaseSchema.hpp>
#include <Crumb/Server/Depot/DepotSchema.hpp>
#include <Crumb/Server/Depot/SecureRandom.hpp>

#include "DepotTestSupport.hpp"

#include <algorithm>

using namespace CR;

namespace {

bool ContainsBytes(ConstByteView haystack, ConstByteView needle)
{
	return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end()) != haystack.end();
}

ConstByteView TextBytes(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}

} // namespace

TEST_CASE("Depot: init makes every table and open reads the server back")
{
	TempPath root("DepotInit", true);
	UUID server_id = UUID::Invalid();

	{
		Depot depot;
		DepotResult<DepotInitInfo> info = depot.Init(root.View(), "admin", "hash");
		REQUIRE(info.has_value());
		CHECK(info->ServerId != UUID::Invalid());
		CHECK(depot.GetServerId() == info->ServerId);
		server_id = info->ServerId;

		DatabasePool::ReaderAccess reader = depot.GetPool().AcquireReader();
		Result<uint32> version = GetSchemaVersion(reader.Get());
		REQUIRE(version.has_value());
		CHECK(*version == GetDepotSchemaSteps().Size());

		for (const char* table : {"Server", "Users", "Tokens", "Depots", "Streams", "Files", "Changes", "Revisions", "Integrations", "Contents", "ContentChunks", "Chunks", "Workspaces", "PendingChanges", "Opened", "Locks", "Shelves", "ShelvedFiles", "TypeMap", "Permissions", "Stacks", "Pancakes"})
		{
			Result<Statement> statement = reader->Prepare("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?1");
			REQUIRE(statement.has_value());
			REQUIRE(statement->BindText(1, table).has_value());
			CHECK_MESSAGE(statement->Step().value_or(false), table);
		}
	}

	{
		Depot again;
		DepotResult<DepotInitInfo> twice = again.Init(root.View(), "admin", "hash");
		REQUIRE_FALSE(twice.has_value());
		CHECK(twice.error().Code() == EErrorCode::AlreadyExists);
	}

	Depot depot;
	REQUIRE(depot.Open(root.View()).has_value());
	CHECK(depot.GetServerId() == server_id);
	DepotResult<DepotUser> admin = depot.FindUser("ADMIN");
	REQUIRE(admin.has_value());
	CHECK(admin->Name == "admin");
	CHECK(admin->PasswordHash == "hash");
	CHECK(CountRows(depot, "Permissions") == 2);

	DepotResult<ChangeId> latest = depot.GetLatestChange();
	REQUIRE(latest.has_value());
	CHECK(*latest == ChangeId{0});

	TempPath empty("DepotEmpty", true);
	Depot missing;
	DepotResult<> opened = missing.Open(empty.View());
	REQUIRE_FALSE(opened.has_value());
	CHECK(opened.error().Code() == EErrorCode::NotFound);
}

TEST_CASE("Depot: users are unique ignoring case")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	DepotResult<UserId> bob = depot.CreateUser("Bob", "");
	REQUIRE(bob.has_value());

	DepotResult<UserId> again = depot.CreateUser("BOB", "");
	REQUIRE_FALSE(again.has_value());
	CHECK(again.error().Code() == EErrorCode::AlreadyExists);

	DepotResult<UserId> bad = depot.CreateUser("bad/name", "");
	REQUIRE_FALSE(bad.has_value());
	CHECK(bad.error().Code() == EErrorCode::InvalidArgument);

	DepotResult<DepotUser> found = depot.FindUser("bob");
	REQUIRE(found.has_value());
	CHECK(found->Id == *bob);
	CHECK(found->Name == "Bob");
	CHECK(found->State == EUserState::Active);

	CHECK(depot.GetUser(*bob).has_value());
	CHECK(depot.FindUser("carol").error().Code() == EErrorCode::NotFound);
	CHECK(depot.GetUser(UserId{999}).error().Code() == EErrorCode::NotFound);
}

TEST_CASE("Depot: tokens validate, expire and are revoked, and only their hash is stored")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	const uint64 day = 24ull * 60 * 60;

	DepotResult<IssuedToken> token = depot.IssueToken(fixture.Admin, Depot::NowSeconds() + day);
	REQUIRE(token.has_value());
	CHECK(token->Text.Size() == 64);
	CHECK(token->User == fixture.Admin);

	DepotResult<IssuedToken> second = depot.IssueToken(fixture.Admin, Depot::NowSeconds() + day);
	REQUIRE(second.has_value());
	CHECK(second->Text != token->Text);

	DepotResult<UserId> user = depot.ValidateToken(token->Text.View());
	REQUIRE(user.has_value());
	CHECK(*user == fixture.Admin);

	DepotResult<IssuedToken> expired = depot.IssueToken(fixture.Admin, Depot::NowSeconds() - 1);
	REQUIRE(expired.has_value());
	CHECK(depot.ValidateToken(expired->Text.View()).error().Code() == EErrorCode::Unauthenticated);

	CHECK(depot.ValidateToken("not a token").error().Code() == EErrorCode::Unauthenticated);
	String zeros;
	zeros.Resize(64, '0');
	CHECK(depot.ValidateToken(zeros.View()).error().Code() == EErrorCode::Unauthenticated);
	CHECK(depot.IssueToken(UserId{999}, Depot::NowSeconds() + day).error().Code() == EErrorCode::NotFound);

	DepotResult<uint64> removed = depot.RemoveExpiredTokens();
	REQUIRE(removed.has_value());
	CHECK(*removed == 1);

	DepotResult<bool> revoked = depot.RevokeToken(token->Text.View());
	REQUIRE(revoked.has_value());
	CHECK(*revoked);
	CHECK(depot.ValidateToken(token->Text.View()).error().Code() == EErrorCode::Unauthenticated);
	CHECK_FALSE(*depot.RevokeToken(token->Text.View()));

	CHECK(depot.ValidateToken(second->Text.View()).has_value());
	DepotResult<uint64> all = depot.RevokeUserTokens(fixture.Admin);
	REQUIRE(all.has_value());
	CHECK(*all == 1);
	CHECK(depot.ValidateToken(second->Text.View()).error().Code() == EErrorCode::Unauthenticated);

	DepotResult<IssuedToken> kept = depot.IssueToken(fixture.Admin, Depot::NowSeconds() + day);
	REQUIRE(kept.has_value());
	const Optional<ContentHash> raw = ContentHash::TryParse(kept->Text.View());
	REQUIRE(raw.HasValue());
	depot.Close();

	const String folder = JoinPath(fixture.Root.View(), Depot::kMetaFolder);

	for (const char* suffix : {"", "-wal"})
	{
		const String path = Format("{}/{}{}", folder, Depot::kDatabaseName, suffix);

		if (!FileExists(path.View()))
		{
			continue;
		}

		Result<ByteBuffer> bytes = ReadFileBytes(path.View());
		REQUIRE(bytes.has_value());
		CHECK_FALSE(ContainsBytes(bytes->ToByteView(), TextBytes(kept->Text.View())));
		CHECK_FALSE(ContainsBytes(
			bytes->ToByteView(),
			ConstByteView(reinterpret_cast<const std::byte*>(raw->Bytes), ContentHash::kSize)));
	}
}

TEST_CASE("Depot: the secure random source fills every byte")
{
	std::byte bytes[64] = {};
	REQUIRE(FillSecureRandom(ByteView(bytes, sizeof(bytes))).has_value());
	const size_t zeros = static_cast<size_t>(std::count(std::begin(bytes), std::end(bytes), std::byte{0}));
	CHECK(zeros < 8);
}

TEST_CASE("Depot: depots come with a Main stream found by its root ignoring case")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;

	DepotResult<DepotStream> main = depot.FindStream("//game/MAIN");
	REQUIRE(main.has_value());
	CHECK(main->Id == fixture.Main);
	CHECK(main->Root == "//Game/Main");
	CHECK(main->Parent == StreamId{});
	CHECK(main->State == EStreamState::Open);

	DepotResult<DepotRecord> twice = depot.CreateDepot("GAME");
	REQUIRE_FALSE(twice.has_value());
	CHECK(twice.error().Code() == EErrorCode::AlreadyExists);
	CHECK(depot.CreateDepot("bad:name").error().Code() == EErrorCode::InvalidArgument);

	DepotResult<DepotRecord> tools = depot.CreateDepot("Tools");
	REQUIRE(tools.has_value());
	CHECK(tools->MainStream != fixture.Main);

	DepotResult<Array<DepotRecord>> depots = depot.ListDepots();
	REQUIRE(depots.has_value());
	REQUIRE(depots->Size() == 2);
	CHECK((*depots)[0].Name == "Game");
	CHECK((*depots)[0].MainStream == fixture.Main);
	CHECK((*depots)[1].Name == "Tools");

	DepotResult<Array<DepotStream>> all = depot.ListStreams();
	REQUIRE(all.has_value());
	CHECK(all->Size() == 2);

	DepotResult<Array<DepotStream>> of_tools = depot.ListStreams(tools->Id);
	REQUIRE(of_tools.has_value());
	REQUIRE(of_tools->Size() == 1);
	CHECK((*of_tools)[0].Root == "//Tools/Main");

	CHECK(depot.FindStream("//Game/Dev").error().Code() == EErrorCode::NotFound);
	CHECK(depot.FindStream("Game/Main").error().Code() == EErrorCode::InvalidArgument);
	CHECK(depot.FindStream("//Game").error().Code() == EErrorCode::InvalidArgument);
	CHECK(depot.GetStream(StreamId{99}).error().Code() == EErrorCode::NotFound);
}

TEST_CASE("Depot: workspaces are made, found, changed and deleted by their owner")
{
	DepotFixture fixture;
	REQUIRE(fixture.SetUp().has_value());
	Depot& depot = fixture.Store;
	DepotResult<UserId> bob = depot.CreateUser("bob", "");
	REQUIRE(bob.has_value());

	DepotResult<DepotWorkspace> clash = fixture.MakeWorkspace("ADMIN-PC", *bob);
	REQUIRE_FALSE(clash.has_value());
	CHECK(clash.error().Code() == EErrorCode::AlreadyExists);

	DepotWorkspaceSettings settings;
	settings.Name = "bob-pc";
	settings.Host = "laptop";
	settings.Root = "C:/Work";
	settings.Stream = fixture.Main;
	settings.View.PushBack("Source/...");
	settings.View.PushBack("-Source/Generated/...");

	DepotWorkspaceSettings bad_view = settings;
	bad_view.View.PushBack("//Game/Main/...");
	CHECK(depot.CreateWorkspace(*bob, bad_view).error().Code() == EErrorCode::InvalidArgument);

	DepotWorkspaceSettings bad_stream = settings;
	bad_stream.Stream = StreamId{77};
	CHECK(depot.CreateWorkspace(*bob, bad_stream).error().Code() == EErrorCode::NotFound);

	DepotResult<DepotWorkspace> made = depot.CreateWorkspace(*bob, settings);
	REQUIRE(made.has_value());
	CHECK(made->Owner == *bob);

	DepotResult<DepotWorkspace> found = depot.FindWorkspace("Bob-PC");
	REQUIRE(found.has_value());
	CHECK(found->Id == made->Id);
	CHECK(found->Settings.Host == "laptop");
	CHECK(found->Settings.Root == "C:/Work");
	CHECK(found->OwnerName == "bob");
	CHECK(found->StreamRoot == "//Game/Main");
	REQUIRE(found->Settings.View.Size() == 2);
	CHECK(found->Settings.View[1] == "-Source/Generated/...");

	DepotResult<Array<DepotWorkspace>> of_bob = depot.ListWorkspaces(*bob);
	REQUIRE(of_bob.has_value());
	CHECK(of_bob->Size() == 1);
	DepotResult<Array<DepotWorkspace>> everyone = depot.ListWorkspaces();
	REQUIRE(everyone.has_value());
	CHECK(everyone->Size() == 2);

	CHECK(depot.GetOwnedWorkspace(made->Id, fixture.Admin).error().Code() == EErrorCode::PermissionDenied);
	CHECK(depot.UpdateWorkspace(made->Id, fixture.Admin, settings).error().Code() == EErrorCode::PermissionDenied);
	CHECK(depot.DeleteWorkspace(made->Id, fixture.Admin).error().Code() == EErrorCode::PermissionDenied);

	DepotWorkspaceSettings renamed = settings;
	renamed.Name = "admin-pc";
	CHECK(depot.UpdateWorkspace(made->Id, *bob, renamed).error().Code() == EErrorCode::AlreadyExists);
	renamed.Name = "bob-laptop";
	renamed.View.Clear();
	renamed.View.PushBack("...");
	DepotResult<DepotWorkspace> updated = depot.UpdateWorkspace(made->Id, *bob, renamed);
	REQUIRE(updated.has_value());
	CHECK(depot.FindWorkspace("bob-pc").error().Code() == EErrorCode::NotFound);
	DepotResult<DepotWorkspace> reread = depot.GetWorkspace(made->Id);
	REQUIRE(reread.has_value());
	CHECK(reread->Settings.Name == "bob-laptop");
	REQUIRE(reread->Settings.View.Size() == 1);

	const DepotAddFile add{"Source/Main.cpp", FileType::Default(EFileTypeBase::Text)};
	REQUIRE(depot.OpenForAdd(made->Id, *bob, Span<const DepotAddFile>(&add, 1)).has_value());
	CHECK(depot.DeleteWorkspace(made->Id, *bob).error().Code() == EErrorCode::InUse);

	DepotResult<DepotStream> tools = depot.CreateDepot("Tools").and_then([&](const DepotRecord& record) {
		return depot.GetStream(record.MainStream);
	});
	REQUIRE(tools.has_value());
	DepotWorkspaceSettings moved = renamed;
	moved.Stream = tools->Id;
	CHECK(depot.UpdateWorkspace(made->Id, *bob, moved).error().Code() == EErrorCode::InUse);

	const PathPattern everything = *PathPattern::Parse("...");
	REQUIRE(depot.RevertFiles(made->Id, *bob, Span<const PathPattern>(&everything, 1)).has_value());
	CHECK(depot.UpdateWorkspace(made->Id, *bob, moved).has_value());
	REQUIRE(depot.DeleteWorkspace(made->Id, *bob).has_value());
	CHECK(depot.GetWorkspace(made->Id).error().Code() == EErrorCode::NotFound);

	DepotResult<DepotWorkspace> busy = fixture.MakeWorkspace("busy", *bob);
	REQUIRE(busy.has_value());
	REQUIRE(depot.OpenForAdd(busy->Id, *bob, Span<const DepotAddFile>(&add, 1)).has_value());
	REQUIRE(depot.DeleteWorkspace(busy->Id, *bob, true).has_value());
	CHECK(CountRows(depot, "Opened") == 0);
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Credentials.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Shared/TempPath.hpp>

#include "ClientTestSupport.hpp"

#include <filesystem>

using namespace CR;

namespace {

FileRecord MakeRecord(StringView path, uint64 change, uint8 content)
{
	FileRecord record;
	record.StreamPath = path;
	record.Change = ChangeId(change);
	record.ContentId.Bytes[0] = content;
	record.Size = 10;

	return record;
}

HaveRow MakeHave(StringView path, uint64 change, uint8 content)
{
	HaveRow row;
	row.Path = path;
	row.Change = ChangeId(change);
	row.ContentId.Bytes[0] = content;

	return row;
}

Workspace MakeLocalWorkspace(const TempPath& folder)
{
	WorkspaceConfig config;
	config.Server = "127.0.0.1:2786";
	config.Name = "plan";
	config.Stream = "//Game/Main";
	REQUIRE(config.View.AddLine("...").has_value());
	Result<Workspace> created = Workspace::Create(folder.View(), config);
	REQUIRE(created.has_value());

	return std::move(*created);
}

} // namespace

TEST_CASE("Server addresses read a host and an optional port")
{
	const Result<ServerAddress> full = ParseServerAddress("example.net:1234");
	REQUIRE(full.has_value());
	CHECK(full->Host.View() == "example.net");
	CHECK(full->Port == 1234);

	const Result<ServerAddress> bare = ParseServerAddress("localhost");
	REQUIRE(bare.has_value());
	CHECK(bare->Port == kDefaultServerPort);

	CHECK_FALSE(ParseServerAddress(":80").has_value());
	CHECK_FALSE(ParseServerAddress("host:0").has_value());
	CHECK_FALSE(ParseServerAddress("host:70000").has_value());
	CHECK_FALSE(ParseServerAddress("host:port").has_value());
}

TEST_CASE("Server addresses read IPv6 hosts in brackets, or bare without a port")
{
	const Result<ServerAddress> bracketed = ParseServerAddress("[::1]:2900");
	REQUIRE(bracketed.has_value());
	CHECK(bracketed->Host.View() == "::1");
	CHECK(bracketed->Port == 2900);

	const Result<ServerAddress> no_port = ParseServerAddress("[fe80::1]");
	REQUIRE(no_port.has_value());
	CHECK(no_port->Host.View() == "fe80::1");
	CHECK(no_port->Port == kDefaultServerPort);

	const Result<ServerAddress> bare = ParseServerAddress("::1");
	REQUIRE(bare.has_value());
	CHECK(bare->Host.View() == "::1");
	CHECK(bare->Port == kDefaultServerPort);

	CHECK_FALSE(ParseServerAddress("[::1").has_value());
	CHECK_FALSE(ParseServerAddress("[::1]x").has_value());
	CHECK_FALSE(ParseServerAddress("[]:80").has_value());
}

TEST_CASE("Credentials keep one token per server in an owner-only file")
{
	const TempPath folder("Credentials", true);
	const String path = folder.Sub("Nested/Credentials.txt");

	Credentials credentials;
	credentials.SetToken("a:1", "token-a");
	credentials.SetToken("b:2", "token-b");
	credentials.SetToken("a:1", "token-a2");
	REQUIRE(credentials.Save(path.View()).has_value());

	const Result<Credentials> loaded = Credentials::Load(path.View());
	REQUIRE(loaded.has_value());
	REQUIRE(loaded->GetEntries().Size() == 2);
	CHECK(*loaded->FindToken("a:1") == "token-a2");
	CHECK(*loaded->FindToken("b:2") == "token-b");
	CHECK_FALSE(loaded->FindToken("c:3").HasValue());

#if !CR_PLATFORM_WINDOWS
	const std::filesystem::perms perms = std::filesystem::status(std::filesystem::path(path.CStr())).permissions();
	CHECK((perms & std::filesystem::perms::all) == (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif

	const Result<Credentials> missing = Credentials::Load(folder.Sub("None.txt").View());
	REQUIRE(missing.has_value());
	CHECK(missing->GetEntries().IsEmpty());

	CHECK_FALSE(Credentials::Parse("server-without-token\n").has_value());
	Credentials removed = *loaded;
	CHECK(removed.RemoveToken("a:1"));
	CHECK_FALSE(removed.RemoveToken("a:1"));
}

TEST_CASE("Sync arguments split into paths and one target change")
{
	const String arguments[] = {String("Source/..."), String("Content@12"), String("@12")};
	const Result<SyncArguments> parsed = ParseSyncArguments(Span<const String>(arguments, 3));
	REQUIRE(parsed.has_value());
	REQUIRE(parsed->Paths.Size() == 2);
	CHECK(parsed->Paths[0].View() == "Source/...");
	CHECK(parsed->Paths[1].View() == "Content");
	REQUIRE(parsed->Target.HasValue());
	CHECK(*parsed->Target == ChangeId(12));

	const Result<SyncArguments> none = ParseSyncArguments(Span<const String>());
	REQUIRE(none.has_value());
	CHECK(none->Paths.IsEmpty());
	CHECK_FALSE(none->Target.HasValue());

	const String disagree[] = {String("@3"), String("@4")};
	CHECK_FALSE(ParseSyncArguments(Span<const String>(disagree, 2)).has_value());

	const String revision[] = {String("File.txt#3")};
	const Result<SyncArguments> parsed_rev = ParseSyncArguments(Span<const String>(revision, 1));
	REQUIRE(parsed_rev.has_value());
	REQUIRE(parsed_rev->Paths.Size() == 1);
	CHECK(parsed_rev->Paths[0].View() == "File.txt");
	REQUIRE(parsed_rev->TargetRevision.HasValue());
	CHECK(*parsed_rev->TargetRevision == 3);

	const String remove_spec[] = {String("File.txt#none")};
	const Result<SyncArguments> parsed_none = ParseSyncArguments(Span<const String>(remove_spec, 1));
	REQUIRE(parsed_none.has_value());
	CHECK(parsed_none->bNone);
	REQUIRE(parsed_none->Paths.Size() == 1);
	CHECK(parsed_none->Paths[0].View() == "File.txt");

	const String head_spec[] = {String("File.txt#head")};
	const Result<SyncArguments> parsed_head = ParseSyncArguments(Span<const String>(head_spec, 1));
	REQUIRE(parsed_head.has_value());
	CHECK_FALSE(parsed_head->bNone);
	CHECK_FALSE(parsed_head->Target.HasValue());
	CHECK_FALSE(parsed_head->TargetRevision.HasValue());
}

TEST_CASE("Sync plans each file from its target, have row and disk")
{
	SyncCandidate candidate;
	candidate.StreamPath = "A.txt";

	SUBCASE("A file only the target has is added, unless something else is in the way")
	{
		candidate.Target = MakeRecord("A.txt", 3, 1);
		candidate.Local = ELocalFileState::Missing;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Add);
		candidate.Local = ELocalFileState::Untracked;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Blocked);
		CHECK(PlanSyncFile(candidate, true) == ESyncAction::Add);
		candidate.Local = ELocalFileState::UntrackedSameAsTarget;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Refresh);
	}

	SUBCASE("A file whose content already matches only moves its have row unless forced")
	{
		candidate.Target = MakeRecord("A.txt", 3, 1);
		candidate.Have = MakeHave("A.txt", 2, 1);
		candidate.Local = ELocalFileState::SameAsHave;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Refresh);
		CHECK(PlanSyncFile(candidate, true) == ESyncAction::Update);
		candidate.Have = MakeHave("A.txt", 3, 1);
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Unchanged);
		CHECK(PlanSyncFile(candidate, true) == ESyncAction::Update);
	}

	SUBCASE("A file with new content is updated, unless hijacked")
	{
		candidate.Target = MakeRecord("A.txt", 3, 2);
		candidate.Have = MakeHave("A.txt", 2, 1);
		candidate.Local = ELocalFileState::SameAsHave;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Update);
		candidate.Local = ELocalFileState::DiffersFromHave;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Blocked);
		CHECK(PlanSyncFile(candidate, true) == ESyncAction::Update);
		candidate.Local = ELocalFileState::Missing;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Update);
	}

	SUBCASE("A file the target lacks is deleted, unless hijacked")
	{
		candidate.Have = MakeHave("A.txt", 2, 1);
		candidate.Local = ELocalFileState::SameAsHave;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Delete);
		candidate.Local = ELocalFileState::DiffersFromHave;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Blocked);
		CHECK(PlanSyncFile(candidate, true) == ESyncAction::Delete);
		candidate.Have = Optional<HaveRow>();
		candidate.Local = ELocalFileState::Untracked;
		CHECK(PlanSyncFile(candidate, false) == ESyncAction::Unchanged);
	}

	SUBCASE("An opened file is never touched")
	{
		candidate.Target = MakeRecord("A.txt", 3, 2);
		candidate.Have = MakeHave("A.txt", 2, 1);
		candidate.bOpened = true;
		CHECK(PlanSyncFile(candidate, true) == ESyncAction::SkipOpened);
	}
}

TEST_CASE("A sync deleting 20 or more files and a quarter or more of the workspace needs leave")
{
	CHECK_FALSE(IsMassDelete(0, 0));
	CHECK_FALSE(IsMassDelete(19, 19));
	CHECK(IsMassDelete(20, 20));
	CHECK(IsMassDelete(20, 80));
	CHECK_FALSE(IsMassDelete(20, 81));
	CHECK(IsMassDelete(22500, 22500));
	CHECK_FALSE(IsMassDelete(2000, 22500));
}

TEST_CASE("Change numbers read with or without an @")
{
	CHECK(*ParseChangeNumber("12") == ChangeId(12));
	CHECK(*ParseChangeNumber("@7") == ChangeId(7));
	CHECK_FALSE(ParseChangeNumber("p31").has_value());
	CHECK_FALSE(ParseChangeNumber("0").has_value());
	CHECK_FALSE(ParseChangeNumber("twelve").has_value());
}

TEST_CASE("Planning an add expands folders and patterns and says why files are left out")
{
	const TempPath folder("PlanAdd", true);
	Workspace workspace = MakeLocalWorkspace(folder);
	const StringView root = workspace.GetRoot();
	WriteTestText(JoinPath(root, "Source/Main.cpp").View(), "int main() {}\n");
	WriteTestText(JoinPath(root, "Source/Deep/Util.cpp").View(), "void util() {}\n");
	WriteTestText(JoinPath(root, "Source/Deep/Notes.tmp").View(), "ignored\n");
	WriteTestBytes(JoinPath(root, "Content/Hero.bin").View(), MakeNoiseBytes(1000, 5).ToByteView());
	WriteTestText(JoinPath(root, "Content/Bad#Name.txt").View(), "refused\n");
	WriteTestText(JoinPath(root, ".crumbignore").View(), "*.tmp\n");

	const String paths[] = {String("Source"), String("Content/..."), String("Missing.txt"), String("Source/Main.cpp")};
	AddFilesOptions options;
	options.Paths = Span<const String>(paths, 4);
	options.CurrentFolder = root;
	const ClientResult<AddFilesResult> plan = PlanAddFiles(workspace, options);
	REQUIRE(plan.has_value());

	Array<String> added;

	for (const AddedFile& file : plan->Added)
	{
		added.PushBack(file.StreamPath);

		if (file.StreamPath.View() == "Content/Hero.bin")
		{
			CHECK(file.Type == FileType::Default(EFileTypeBase::Binary));
		}
		else
		{
			CHECK(file.Type == FileType::Default(EFileTypeBase::Text));
		}
	}

	REQUIRE(added.Size() == 3);
	CHECK(added.Contains(String("Source/Main.cpp")));
	CHECK(added.Contains(String("Source/Deep/Util.cpp")));
	CHECK(added.Contains(String("Content/Hero.bin")));

	bool bad_name = false;
	bool missing = false;

	for (const SkippedFile& skipped : plan->Skipped)
	{
		bad_name = bad_name || skipped.Path.View() == "Content/Bad#Name.txt";
		missing = missing || skipped.Path.View() == "Missing.txt";
	}

	CHECK(bad_name);
	CHECK(missing);

	HaveRow have;
	have.Path = "Source/Main.cpp";
	have.Type = FileType::Default(EFileTypeBase::Text);
	REQUIRE(workspace.GetHaveList().Upsert(Span<const HaveRow>(&have, 1)).has_value());
	options.Type = FileType::Default(EFileTypeBase::Binary);
	const ClientResult<AddFilesResult> second = PlanAddFiles(workspace, options);
	REQUIRE(second.has_value());
	CHECK(second->Added.Size() == 2);

	for (const AddedFile& file : second->Added)
	{
		CHECK(file.Type == FileType::Default(EFileTypeBase::Binary));
	}
}

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>

#include "WorkspaceTestSupport.hpp"

#include <Shared/TempPath.hpp>

#include <filesystem>

using namespace CR;

namespace {


String ToUpperAscii(StringView path)
{
	String upper = path;

	for (size_t index = 0; index < upper.Size(); ++index)
	{
		if (upper[index] >= 'a' && upper[index] <= 'z')
		{
			upper[index] = static_cast<char>(upper[index] - 'a' + 'A');
		}
	}

	return upper;
}


String CanonicalOf(StringView path)
{
	const std::filesystem::path canonical =
		std::filesystem::canonical(std::filesystem::path(std::string(path.Data(), path.Size())));

	return StringView(canonical.generic_string());
}

} // namespace

TEST_CASE("Workspace: create makes the state folder, and find walks up from nested folders")
{
	const TempPath folder("WorkspaceFind", true);
	const String root = folder.Sub("Ws");

	Result<Workspace> created = Workspace::Create(root.View(), MakeTestConfig());
	REQUIRE(created.has_value());
	CHECK(created->GetRoot() == root);
	CHECK(FileExists(Format("{}/.crumb/Workspace.cdf", root).View()));
	CHECK(FileExists(Format("{}/.crumb/State.db", root).View()));
	CHECK(FolderExists(Format("{}/.crumb/Cache", root).View()));
	CHECK(FolderExists(Format("{}/.crumb/Tmp", root).View()));
	CHECK(created->GetConfig().Stream == "//Game/Main");

	const String nested = Format("{}/Source/Deep/Deeper", root);
	REQUIRE(CreateFolders(nested.View()).has_value());

	Result<String> found = Workspace::FindRoot(nested.View());
	REQUIRE(found.has_value());
	CHECK(*found == root);

	Result<String> found_with_dots = Workspace::FindRoot(Format("{}/Source/Deep/../Deep/", root).View());
	REQUIRE(found_with_dots.has_value());
	CHECK(*found_with_dots == root);

	Result<Workspace> opened = Workspace::Find(nested.View());
	REQUIRE(opened.has_value());
	CHECK(opened->GetConfig().Name == "test-workspace");

	const String outside = folder.Sub("Outside");
	REQUIRE(CreateFolders(outside.View()).has_value());
	Result<String> not_found = Workspace::FindRoot(outside.View());
	REQUIRE_FALSE(not_found.has_value());
	CHECK(not_found.error().Message().Contains(StringView("not in a workspace")));

	CHECK_FALSE(Workspace::Create(nested.View(), MakeTestConfig()).has_value());
	CHECK_FALSE(Workspace::Create(root.View(), MakeTestConfig()).has_value());

	WorkspaceConfig bad = MakeTestConfig();
	bad.Stream = "Game/Main";
	CHECK_FALSE(Workspace::Create(outside.View(), bad).has_value());
	CHECK_FALSE(FolderExists(Format("{}/.crumb", outside).View()));

	REQUIRE(RemoveFolder(Format("{}/.crumb/Tmp", root).View()).has_value());
	REQUIRE(Workspace::Open(root.View()).has_value());
	CHECK(FolderExists(Format("{}/.crumb/Tmp", root).View()));

	WorkspaceConfig changed = opened->GetConfig();
	changed.LineEndings = ELineEndings::CRLF;
	REQUIRE(opened->SetConfig(changed).has_value());
	Result<Workspace> reopened = Workspace::Open(root.View());
	REQUIRE(reopened.has_value());
	CHECK(reopened->GetConfig().LineEndings == ELineEndings::CRLF);

	const String temp = opened->MakeTempPath();
	CHECK(temp.View().StartsWith(opened->GetTempFolder().View()));
	CHECK(temp != opened->MakeTempPath());
}

TEST_CASE("Workspace: paths convert between local, stream and depot forms")
{
	const TempPath folder("WorkspacePaths", true);
	const String root = folder.Sub("Ws");
	Result<Workspace> workspace = Workspace::Create(root.View(), MakeTestConfig());
	REQUIRE(workspace.has_value());

	Result<String> plain = workspace->ToStreamPath(Format("{}/Source/Main.cpp", root).View());
	REQUIRE(plain.has_value());
	CHECK(*plain == "Source/Main.cpp");

	Result<String> dotted = workspace->ToStreamPath(Format("{}/Source/./Sub/../Main.cpp", root).View());
	REQUIRE(dotted.has_value());
	CHECK(*dotted == "Source/Main.cpp");

	CHECK_FALSE(workspace->ToStreamPath(Format("{}/Other/Main.cpp", folder.Path()).View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath(Format("{}2/Main.cpp", root).View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath(Format("{}/../Main.cpp", root).View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath(root.View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath(Format("{}/.crumb/State.db", root).View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath(Format("{}/.CRUMB/State.db", root).View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath("Source/Main.cpp").has_value());
	CHECK_FALSE(workspace->ToStreamPath(Format("{}/Bad:Name.txt", root).View()).has_value());
	CHECK_FALSE(workspace->ToStreamPath(Format("{}/Name@2.txt", root).View()).has_value());

	Result<String> decomposed = workspace->ToStreamPath(Format("{}/Cafe\xCC\x81/Menu.txt", root).View());
	REQUIRE(decomposed.has_value());
	CHECK(*decomposed == "Caf\xC3\xA9/Menu.txt");

	Result<String> keeps_case = workspace->ToStreamPath(Format("{}/SOURCE/main.CPP", root).View());
	REQUIRE(keeps_case.has_value());
	CHECK(*keeps_case == "SOURCE/main.CPP");

#if CR_PLATFORM_MACOS || CR_PLATFORM_WINDOWS
	Result<String> root_case = workspace->ToStreamPath(Format("{}/Source/Main.cpp", ToUpperAscii(root.View())).View());
	REQUIRE(root_case.has_value());
	CHECK(*root_case == "Source/Main.cpp");
#endif

	const String canonical_root = CanonicalOf(root.View());
	Result<String> through_link = workspace->ToStreamPath(Format("{}/Source/Main.cpp", canonical_root).View());
	REQUIRE(through_link.has_value());
	CHECK(*through_link == "Source/Main.cpp");

	Result<String> local = workspace->ToLocalPath("Source/Main.cpp");
	REQUIRE(local.has_value());
	CHECK(*local == Format("{}/Source/Main.cpp", root));
	CHECK_FALSE(workspace->ToLocalPath("../Escape.txt").has_value());
	CHECK_FALSE(workspace->ToLocalPath(".crumb/State.db").has_value());

	Result<DepotPath> depot = workspace->ToDepotPath("Source/Main.cpp");
	REQUIRE(depot.has_value());
	CHECK(depot->View() == "//Game/Main/Source/Main.cpp");

	const String source_folder = Format("{}/Source", root);
	Result<String> relative = workspace->ResolveStreamPath("Sub/A.cpp", source_folder.View());
	REQUIRE(relative.has_value());
	CHECK(*relative == "Source/Sub/A.cpp");

	Result<String> from_root = workspace->ResolveStreamPath("Source/A.cpp", "");
	REQUIRE(from_root.has_value());
	CHECK(*from_root == "Source/A.cpp");

	Result<String> parent = workspace->ResolveStreamPath("../Top.txt", source_folder.View());
	REQUIRE(parent.has_value());
	CHECK(*parent == "Top.txt");

	CHECK_FALSE(workspace->ResolveStreamPath("../../Out.txt", source_folder.View()).has_value());

	Result<String> from_depot = workspace->ResolveStreamPath("//game/MAIN/Source/A.cpp", "");
	REQUIRE(from_depot.has_value());
	CHECK(*from_depot == "Source/A.cpp");
	CHECK_FALSE(workspace->ResolveStreamPath("//Game/Dev/Source/A.cpp", "").has_value());

	Result<String> absolute = workspace->ResolveStreamPath(Format("{}/X.txt", root).View(), source_folder.View());
	REQUIRE(absolute.has_value());
	CHECK(*absolute == "X.txt");

	Result<String> pattern = workspace->ResolveStreamPattern("*.cpp", source_folder.View());
	REQUIRE(pattern.has_value());
	CHECK(*pattern == "Source/*.cpp");

	Result<String> everything = workspace->ResolveStreamPattern("...", source_folder.View());
	REQUIRE(everything.has_value());
	CHECK(*everything == "Source/...");

	Result<String> whole = workspace->ResolveStreamPattern(".", root.View());
	REQUIRE(whole.has_value());
	CHECK(*whole == "...");

	Result<String> depot_pattern = workspace->ResolveStreamPattern("//Game/Main/Content/...", "");
	REQUIRE(depot_pattern.has_value());
	CHECK(*depot_pattern == "Content/...");
	CHECK_FALSE(workspace->ResolveStreamPattern("//Game/Dev/...", "").has_value());

	Result<String> nfd_name = workspace->LocalNameToStreamPath("Cafe\xCC\x81.txt");
	REQUIRE(nfd_name.has_value());
	CHECK(*nfd_name == "Caf\xC3\xA9.txt");
	CHECK_FALSE(workspace->LocalNameToStreamPath("CON.txt").has_value());
}

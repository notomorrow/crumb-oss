// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Crumb/Client/ClientTestSupport.hpp>
#include <Crumb/Client/Pancake/InstallPancake.hpp>

#include <filesystem>
#include <initializer_list>
#include <string>
#include <system_error>

using namespace CR;

namespace {

struct TestFile
{
	const char* pPath;
	const char* pText;
};

void MakeBuild(StringView folder, StringView version, uint32 number, std::initializer_list<TestFile> files, StringView stack = "app")
{
	InstalledPancake pancake;
	pancake.Server = "127.0.0.1:2786";
	pancake.Stack = stack;
	pancake.Version = version;
	pancake.Number = number;
	pancake.Change = ChangeId(number);

	for (const TestFile& file : files)
	{
		WriteTestText(JoinPath(folder, file.pPath).View(), file.pText);
		pancake.Files.PushBack(String(file.pPath));
	}

	REQUIRE(pancake.Save(folder).has_value());
}

String ReadText(StringView folder, StringView path)
{
	const ByteBuffer bytes = ReadTestBytes(JoinPath(folder, path).View());

	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

bool Exists(StringView folder, StringView path)
{
	return FileExists(JoinPath(folder, path).View());
}

std::filesystem::path ToTestPath(StringView path)
{
	return std::filesystem::path(std::string(path.Data(), path.Size()));
}

bool MakeFolderLink(StringView link, StringView target)
{
#if CR_PLATFORM_WINDOWS
	const std::string native_link = ToTestPath(link).make_preferred().string();
	const std::string native_target = ToTestPath(target).make_preferred().string();
	const String args[] = {
		String("/c"),
		String("mklink"),
		String("/J"),
		String(StringView(native_link.data(), native_link.size())),
		String(StringView(native_target.data(), native_target.size()))};
	Result<ChildProcess> made = ChildProcess::Start("cmd", Span<const String>(args, 5), StringView());

	if (!made)
	{
		return false;
	}

	const Result<int32> exit = made->Wait();

	return exit && *exit == 0;
#else
	std::error_code error;
	std::filesystem::create_directory_symlink(ToTestPath(target), ToTestPath(link), error);

	return !error;
#endif
}

} // namespace

TEST_CASE("InstallPancake: an update swaps the pancake's files and keeps the others")
{
	TempPath root("InstallPancake", true);
	const String one = root.Sub("One");
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	MakeBuild(one.View(), "1.0", 1, {{"app.exe", "one"}, {"Data/Old.txt", "old"}});
	MakeBuild(two.View(), "2.0", 2, {{"app.exe", "two"}, {"Data/New.txt", "new"}, {"Settings.ini", "default"}});

	Result<InstallPancakeResult> installed = InstallPancake(one.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(installed->Pancake.Version == "1.0");
	CHECK(installed->NumCarriedOver == 0);
	CHECK(ReadText(app.View(), "app.exe") == "one");

	WriteTestText(JoinPath(app.View(), "Logs/Today.log").View(), "log");
	WriteTestText(JoinPath(app.View(), "Settings.ini").View(), "mine");

	installed = InstallPancake(two.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(installed->NumCarriedOver == 2);
	CHECK(installed->LeftBehind.IsEmpty());
	CHECK(ReadText(app.View(), "app.exe") == "two");
	CHECK(ReadText(app.View(), "Data/New.txt") == "new");
	CHECK_FALSE(Exists(app.View(), "Data/Old.txt"));
	CHECK(ReadText(app.View(), "Logs/Today.log") == "log");
	CHECK(ReadText(app.View(), "Settings.ini") == "default");
	CHECK(ReadText(app.View(), "Settings.ini.old") == "mine");
	CHECK_FALSE(FolderExists(root.Sub("App.pancake-old").View()));
	CHECK_FALSE(FolderExists(root.Sub("App.pancake-new").View()));

	const Result<Optional<InstalledPancake>> marker = InstalledPancake::Load(app.View());
	REQUIRE(marker.has_value());
	REQUIRE(marker->HasValue());
	CHECK((*marker)->Version == "2.0");
	CHECK(ReadText(two.View(), "app.exe") == "two");
}

TEST_CASE("InstallPancake: a folder Pancake didn't install into is left alone")
{
	TempPath root("InstallForeign", true);
	const String build = root.Sub("Build");
	MakeBuild(build.View(), "1.0", 1, {{"app.exe", "one"}});

	const String documents = root.Sub("Documents");
	WriteTestText(JoinPath(documents.View(), "Thesis.txt").View(), "years of work");
	CHECK_FALSE(InstallPancake(build.View(), documents.View()).has_value());
	CHECK(ReadText(documents.View(), "Thesis.txt") == "years of work");
	CHECK_FALSE(Exists(documents.View(), "app.exe"));

	const String other = root.Sub("Other");
	MakeBuild(other.View(), "1.0", 1, {{"other.exe", "other"}}, "other");
	CHECK_FALSE(InstallPancake(build.View(), other.View()).has_value());
	CHECK(Exists(other.View(), "other.exe"));

	const String app = root.Sub("App");
	WriteTestText(root.Sub("App.pancake-new/Thesis.txt").View(), "more work");
	CHECK_FALSE(InstallPancake(build.View(), app.View()).has_value());
	CHECK(FileExists(root.Sub("App.pancake-new/Thesis.txt").View()));

	const String empty = root.Sub("Empty");
	REQUIRE(CreateFolders(empty.View()).has_value());
	CHECK(InstallPancake(build.View(), empty.View()).has_value());
	CHECK(Exists(empty.View(), "app.exe"));

	CHECK_FALSE(InstallPancake(documents.View(), root.Sub("Elsewhere").View()).has_value());
	CHECK_FALSE(CheckInstallFolder("Relative/App", "app").has_value());
}

TEST_CASE("InstallPancake: a swap that was cut short is finished or undone by the next one")
{
	TempPath root("InstallCut", true);
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	const String outgoing = root.Sub("App.pancake-old");
	MakeBuild(two.View(), "2.0", 2, {{"app.exe", "two"}});

	MakeBuild(outgoing.View(), "1.0", 1, {{"app.exe", "one"}});
	WriteTestText(JoinPath(outgoing.View(), "Mine.txt").View(), "mine");
	Result<InstallPancakeResult> installed = InstallPancake(two.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(ReadText(app.View(), "app.exe") == "two");
	CHECK(ReadText(app.View(), "Mine.txt") == "mine");
	CHECK_FALSE(FolderExists(outgoing.View()));

	MakeBuild(outgoing.View(), "1.0", 1, {{"app.exe", "one"}});
	WriteTestText(JoinPath(outgoing.View(), "Late.txt").View(), "late");
	installed = InstallPancake(two.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(ReadText(app.View(), "Late.txt") == "late");
	CHECK(ReadText(app.View(), "Mine.txt") == "mine");
	CHECK_FALSE(FolderExists(outgoing.View()));
}

TEST_CASE("InstallPancake: a link the user put in the folder moves as a link, and what it leads to stays where it is")
{
	TempPath root("InstallLink", true);
	const String one = root.Sub("One");
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	const String saves = root.Sub("Saves");
	MakeBuild(one.View(), "1.0", 1, {{"app.exe", "one"}});
	MakeBuild(two.View(), "2.0", 2, {{"app.exe", "two"}});
	REQUIRE(InstallPancake(one.View(), app.View()).has_value());

	WriteTestText(JoinPath(saves.View(), "Game.sav").View(), "progress");
	WriteTestText(JoinPath(saves.View(), "app.exe").View(), "not the app");
	REQUIRE(MakeFolderLink(JoinPath(app.View(), "Saves").View(), saves.View()));
	REQUIRE(Exists(app.View(), "Saves/Game.sav"));

	const Result<InstallPancakeResult> installed = InstallPancake(two.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(installed->LeftBehind.IsEmpty());
	CHECK(ReadText(app.View(), "app.exe") == "two");
	REQUIRE(FolderExists(saves.View()));
	REQUIRE(Exists(saves.View(), "Game.sav"));
	CHECK(ReadText(saves.View(), "Game.sav") == "progress");
	CHECK(ReadText(saves.View(), "app.exe") == "not the app");

	WriteTestText(JoinPath(saves.View(), "Later.sav").View(), "more");
	CHECK(Exists(app.View(), "Saves/Later.sav"));
}

TEST_CASE("InstallPancake: every file of the user's is kept when names clash, and so are empty folders")
{
	TempPath root("InstallClash", true);
	const String one = root.Sub("One");
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	MakeBuild(one.View(), "1.0", 1, {{"app.exe", "one"}});
	MakeBuild(two.View(), "2.0", 2, {{"app.exe", "two"}, {"B.txt", "shipped"}, {"B.txt.old", "shipped old"}});
	REQUIRE(InstallPancake(one.View(), app.View()).has_value());
	WriteTestText(JoinPath(app.View(), "B.txt").View(), "mine");
	WriteTestText(JoinPath(app.View(), "B.txt.old").View(), "mine, older");
	WriteTestText(JoinPath(app.View(), "B.txt.old2").View(), "mine, oldest");
	REQUIRE(CreateFolders(JoinPath(app.View(), "Plugins/Empty").View()).has_value());

	const Result<InstallPancakeResult> installed = InstallPancake(two.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(installed->NumCarriedOver == 3);
	CHECK(installed->LeftBehind.IsEmpty());
	CHECK(ReadText(app.View(), "B.txt") == "shipped");
	CHECK(ReadText(app.View(), "B.txt.old") == "shipped old");
	CHECK(FolderExists(JoinPath(app.View(), "Plugins/Empty").View()));

	Array<ListedFile> files;
	REQUIRE(ListFiles(app.View(), {}, files).has_value());
	size_t kept = 0;

	for (const ListedFile& file : files)
	{
		const String text = ReadText(app.View(), file.Path.View());
		kept += text == "mine" || text == "mine, older" || text == "mine, oldest" ? 1 : 0;
	}

	CHECK(kept == 3);
}

TEST_CASE("InstallPancake: a folder is only taken for empty when nothing at all is in it, and never through a link")
{
	TempPath root("InstallOdd", true);
	const String build = root.Sub("Build");
	const String outside = root.Sub("Outside");
	MakeBuild(build.View(), "1.0", 1, {{"app.exe", "one"}});
	WriteTestText(JoinPath(outside.View(), "Thesis.txt").View(), "years of work");

	const String linked = root.Sub("Linked");
	REQUIRE(CreateFolders(linked.View()).has_value());
	REQUIRE(MakeFolderLink(JoinPath(linked.View(), "Outside").View(), outside.View()));
	CHECK_FALSE(InstallPancake(build.View(), linked.View()).has_value());
	CHECK(Exists(linked.View(), "Outside/Thesis.txt"));

	const String layout = root.Sub("Layout");
	REQUIRE(CreateFolders(JoinPath(layout.View(), "Projects/Next").View()).has_value());
	CHECK_FALSE(InstallPancake(build.View(), layout.View()).has_value());
	CHECK(FolderExists(JoinPath(layout.View(), "Projects/Next").View()));

	const String real = root.Sub("Real");
	const String link = root.Sub("Link");
	REQUIRE(InstallPancake(build.View(), real.View()).has_value());
	REQUIRE(MakeFolderLink(link.View(), real.View()));
	CHECK_FALSE(InstallPancake(build.View(), link.View()).has_value());
	CHECK(Exists(real.View(), "app.exe"));
	CHECK(Exists(link.View(), "app.exe"));
	CHECK(Exists(outside.View(), "Thesis.txt"));
}

#if CR_PLATFORM_LINUX

TEST_CASE("InstallPancake: a user's file whose name differs only in case is kept")
{
	TempPath root("InstallCase", true);
	const String one = root.Sub("One");
	const String app = root.Sub("App");
	MakeBuild(one.View(), "1.0", 1, {{"config.json", "shipped"}});
	REQUIRE(InstallPancake(one.View(), app.View()).has_value());
	WriteTestText(JoinPath(app.View(), "Config.json").View(), "mine");
	REQUIRE(InstallPancake(one.View(), app.View()).has_value());
	CHECK(ReadText(app.View(), "Config.json") == "mine");
	CHECK(ReadText(app.View(), "config.json") == "shipped");
}

#endif

#if CR_PLATFORM_WINDOWS || CR_PLATFORM_LINUX

namespace {

#	if CR_PLATFORM_WINDOWS
constexpr const char* kShell = "C:/Windows/System32/cmd.exe";
constexpr const char* kShellFlag = "/c";
constexpr const char* kShellWait = "ping -n 4 127.0.0.1";
#	else
constexpr const char* kShell = "/bin/sh";
constexpr const char* kShellFlag = "-c";
constexpr const char* kShellWait = "sleep 3; true";
#	endif

void InstallShellApp(StringView one, StringView two, StringView app)
{
	const ByteBuffer shell = ReadTestBytes(kShell);
	const String program = JoinPath(one, "app.exe");
	MakeBuild(one, "1.0", 1, {{"app.exe", ""}});
	REQUIRE(WriteFileFlushed(program.View(), ConstByteView(shell.Data(), shell.Size())).has_value());
	REQUIRE(SetFileExecutable(program.View(), true).has_value());
	MakeBuild(two, "2.0", 2, {{"app.exe", "two"}});
	REQUIRE(InstallPancake(one, app).has_value());
}

Result<ChildProcess> StartWaiting(StringView program, StringView folder)
{
	const String args[] = {String(kShellFlag), String(kShellWait)};

	return ChildProcess::Start(program, Span<const String>(args, 2), folder);
}

} // namespace

TEST_CASE("InstallPancake: a running program is waited for, and left as it was when the wait runs out")
{
	TempPath root("InstallRunning", true);
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	const String program = JoinPath(app.View(), "app.exe");
	InstallShellApp(root.Sub("One").View(), two.View(), app.View());
	CHECK_FALSE(IsFileInUse(program.View()));

	Result<ChildProcess> user = StartWaiting(program.View(), root.View());
	REQUIRE(user.has_value());
	CHECK(IsFileInUse(program.View()));

	CHECK_FALSE(InstallPancake(two.View(), app.View()).has_value());
	CHECK(IsFileInUse(program.View()));
	CHECK_FALSE(FolderExists(root.Sub("App.pancake-new").View()));
	CHECK_FALSE(FolderExists(root.Sub("App.pancake-old").View()));

	const Result<InstallPancakeResult> installed = InstallPancake(two.View(), app.View(), 30);
	REQUIRE(installed.has_value());
	CHECK(installed->LeftBehind.IsEmpty());
	CHECK(installed->NumCarriedOver == 0);
	CHECK(ReadText(app.View(), "app.exe") == "two");
	CHECK_FALSE(FolderExists(root.Sub("App.pancake-old").View()));
	(void)user->Wait();
}

#endif

#if CR_PLATFORM_WINDOWS

TEST_CASE("InstallPancake: a program working in the folder is waited for too")
{
	TempPath root("InstallInUse", true);
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	InstallShellApp(root.Sub("One").View(), two.View(), app.View());

	Result<ChildProcess> user = StartWaiting(kShell, app.View());
	REQUIRE(user.has_value());
	CHECK_FALSE(InstallPancake(two.View(), app.View()).has_value());
	CHECK_FALSE(FolderExists(root.Sub("App.pancake-new").View()));

	const Result<InstallPancakeResult> installed = InstallPancake(two.View(), app.View(), 30);
	REQUIRE(installed.has_value());
	CHECK(ReadText(app.View(), "app.exe") == "two");
	(void)user->Wait();
}

TEST_CASE("InstallPancake: an old folder only partly removed is not mistaken for the user's files")
{
	TempPath root("InstallPartly", true);
	const String two = root.Sub("Two");
	const String app = root.Sub("App");
	const String outgoing = root.Sub("App.pancake-old");
	InstallShellApp(root.Sub("One").View(), two.View(), app.View());
	REQUIRE(CopyFolder(root.Sub("One").View(), outgoing.View()).has_value());

	Result<ChildProcess> user = StartWaiting(JoinPath(outgoing.View(), "app.exe").View(), root.View());
	REQUIRE(user.has_value());
	CHECK_FALSE(InstallPancake(two.View(), app.View()).has_value());
	CHECK(FileExists(JoinPath(outgoing.View(), InstalledPancake::kFileName).View()));
	(void)user->Wait();

	const Result<InstallPancakeResult> installed = InstallPancake(two.View(), app.View());
	REQUIRE(installed.has_value());
	CHECK(installed->NumCarriedOver == 0);
	CHECK_FALSE(Exists(app.View(), "app.exe.old"));
	CHECK_FALSE(FolderExists(outgoing.View()));
}

#endif

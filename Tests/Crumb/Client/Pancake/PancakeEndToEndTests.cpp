// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <doctest/doctest.h>

#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/ClientTestSupport.hpp>
#include <Crumb/Client/Pancake/BuildPancake.hpp>
#include <Crumb/Client/Pancake/InstallPancake.hpp>
#include <Crumb/Client/Pancake/Pancakes.hpp>
#include <Crumb/Client/SubmitChange.hpp>

#include <initializer_list>

using namespace CR;

namespace {

#if CR_PLATFORM_WINDOWS
constexpr const char* kScriptName = "Pack.cmd";
constexpr const char* kStep = "cmd /c .\\\\Pack.cmd {Version} {Change}";
constexpr const char* kScript =
	"@echo off\r\n"
	"echo Packing %1\r\n"
	"if not exist Out mkdir Out\r\n"
	"> Out\\app.txt echo %1 at %2\r\n"
	"copy /y App.txt Out\\source.txt > nul\r\n"
	"copy /y ..\\lib\\Lib.txt Out\\lib.txt > nul\r\n"
	"echo x>> Runs.txt\r\n"
	"attrib -r App.txt\r\n"
	"echo changed by the build> App.txt\r\n"
	"if exist Fail.txt exit /b 3\r\n"
	"exit /b 0\r\n";
#else
constexpr const char* kScriptName = "Pack.sh";
constexpr const char* kStep = "/bin/sh Pack.sh {Version} {Change}";
constexpr const char* kScript =
	"echo Packing $1\n"
	"mkdir -p Out\n"
	"echo $1 at $2 > Out/app.txt\n"
	"cp -f App.txt Out/source.txt\n"
	"cp -f ../lib/Lib.txt Out/lib.txt\n"
	"echo x >> Runs.txt\n"
	"chmod u+w App.txt\n"
	"echo changed by the build > App.txt\n"
	"if [ -e Fail.txt ]; then exit 3; fi\n";
#endif

struct TestFile
{
	const char* pPath;
	String Text;
};

template <typename T>
void RequireOk(const ClientResult<T>& result)
{
	if (!result)
	{
		FAIL(ToTestText(result.error().Message()));
	}
}

ChangeId Submit(TestWorkspace& workspace, std::initializer_list<TestFile> files)
{
	const String root(workspace.Local.GetRoot());
	Array<String> added;
	Array<String> edited;

	for (const TestFile& file : files)
	{
		const bool exists = FileExists(JoinPath(root.View(), file.pPath).View());
		(exists ? edited : added).PushBack(String(file.pPath));
	}

	if (!edited.IsEmpty())
	{
		CheckoutOptions checkout;
		checkout.Paths = Span<const String>(edited.Data(), edited.Size());
		checkout.CurrentFolder = root.View();
		RequireOk(CheckoutFiles(workspace.Local, workspace.Session, checkout));
	}

	for (const TestFile& file : files)
	{
		WriteTestText(JoinPath(root.View(), file.pPath).View(), file.Text.View());
	}

	if (!added.IsEmpty())
	{
		AddFilesOptions add;
		add.Paths = Span<const String>(added.Data(), added.Size());
		add.CurrentFolder = root.View();
		RequireOk(AddFiles(workspace.Local, workspace.Session, add));
	}

	SubmitOptions submit;
	submit.Description = "Test change";
	const ClientResult<SubmitChangeResult> submitted = SubmitChange(workspace.Local, workspace.Session, submit);
	RequireOk(submitted);

	return submitted->Change;
}

String MakeRecipe(StringView step, StringView needs = "lib = \"//Lib/Main\"", StringView run = "app.txt")
{
	return Format(
		"Pancake {{\n\tNeeds = {{ {} }}\n\tBuild = {{\n\t\tSteps = [\"{}\"]\n\t\tOutput = \"Out\"\n\t\tRun = \"{}\"\n\t}}\n}}\n",
		needs,
		step,
		run);
}

PancakeRecord Publish(Connection& connection, StringView version, ChangeId change = kHeadChange)
{
	PublishPancakeOptions options;
	options.Stack = "app";
	options.Version = version;
	options.Change = change;
	options.Notes = Format("Notes for {}", version);
	const ClientResult<PublishPancakeResult> published = PublishPancake(connection, options);
	RequireOk(published);

	return published->Pancake;
}

String ReadLine(StringView folder, StringView path)
{
	const ByteBuffer bytes = ReadTestBytes(JoinPath(folder, path).View());

	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()).Trimmed());
}

struct PancakeTest
{
	TestServer Server;
	TestWorkspace App;
	TestWorkspace Lib;
	String Work;

	bool Start()
	{
		if (!Server.Start())
		{
			return false;
		}

		ClientResult<Connection> admin = Server.Connect();
		RequireOk(admin);
		CreateDepotRequest depot;
		depot.Name = "Lib";
		RequireOk(admin->Request<CreateDepotResponse>(depot));

		App = CreateTestWorkspace(Server, "app-pc", Server.Sub("AppWork").View());

		CreateWorkspaceOptions lib;
		lib.Name = "lib-pc";
		lib.Stream = "//Lib/Main";
		lib.Root = Server.Sub("LibWork");
		lib.LineEndings = ELineEndings::LF;
		RequireOk(CreateWorkspace(*admin, lib));
		RequireOk(admin->UseWorkspace("lib-pc"));
		Result<Workspace> opened = Workspace::Open(lib.Root.View());
		REQUIRE(opened.has_value());
		Lib = TestWorkspace{std::move(*opened), std::move(*admin)};

		Work = Server.Sub("Pancakes");
		RequireOk(CreateStack(App.Session, "app", kTestStream));

		return true;
	}

	ClientResult<BuiltPancake> Build(const PancakeRecord& pancake, bool rebuild = false)
	{
		BuildPancakeOptions options;
		options.WorkFolder = Work;
		options.bRebuild = rebuild;

		return BuildPancake(App.Session, pancake, options);
	}
};

} // namespace

TEST_CASE("Pancake: a published change builds on the client, installs and updates")
{
	PancakeTest test;

	if (!test.Start())
	{
		return;
	}

	Submit(test.Lib, {{"Lib.txt", "lib one"}});
	const ChangeId first = Submit(test.App, {{"App.txt", "app one"}, {kScriptName, kScript}, {"Pancake.cdf", MakeRecipe(kStep)}, {"Gone.txt", "x"}});
	const PancakeRecord one = Publish(test.App.Session, "1.0");
	CHECK(one.Change == first);
	CHECK(one.Stream == kTestStream);

	const ClientResult<bool> has_recipe = HasPancakeRecipe(test.App.Session, kTestStream, first);
	RequireOk(has_recipe);
	CHECK(*has_recipe);
	const ClientResult<bool> lib_recipe = HasPancakeRecipe(test.App.Session, "//Lib/Main", first);
	RequireOk(lib_recipe);
	CHECK_FALSE(*lib_recipe);

	Submit(test.Lib, {{"Lib.txt", "lib two"}});
	Submit(test.App, {{"App.txt", "app two"}});

	const String sources = JoinPath(test.Work.View(), "app/Sources/Game");
	const String installed_folder = test.Server.Sub("Installed/App");

	{
		ClientResult<BuiltPancake> built = test.Build(one);
		RequireOk(built);
		CHECK_FALSE(built->bAlreadyBuilt);
		CHECK(ReadLine(built->Folder.View(), "app.txt") == Format("1.0 at {}", first));
		CHECK(ReadLine(built->Folder.View(), "source.txt") == "app one");
		CHECK(ReadLine(built->Folder.View(), "lib.txt") == "lib one");
		CHECK(ReadLine(test.Work.View(), "app/Build.log").View().Contains("Packing 1.0"));
		CHECK(built->Pancake.Run == "app.txt");
		CHECK(built->Pancake.Files.Size() == 3);

		BuildPancakeOptions busy;
		busy.WorkFolder = test.Work;
		CHECK_FALSE(BuildPancake(test.App.Session, one, busy).has_value());

		const Result<InstallPancakeResult> installed = InstallPancake(built->Folder.View(), installed_folder.View());
		REQUIRE(installed.has_value());
	}

	{
		const ClientResult<BuiltPancake> again = test.Build(one);
		RequireOk(again);
		CHECK(again->bAlreadyBuilt);
	}

	CHECK(ReadLine(sources.View(), "Runs.txt") == "x");

	ClientResult<PancakeUpdate> update = CheckForPancakeUpdate(test.App.Session, "app", "1.0");
	RequireOk(update);
	CHECK_FALSE(update->bAvailable);

	const PancakeRecord two = Publish(test.App.Session, "2.0");
	update = CheckForPancakeUpdate(test.App.Session, "app", "1.0");
	RequireOk(update);
	CHECK(update->bAvailable);
	CHECK(update->Top == two);
	CHECK(update->Top.Notes == "Notes for 2.0");

	CHECK(ReadLine(sources.View(), "App.txt") == "changed by the build");

	{
		const ClientResult<BuiltPancake> built = test.Build(update->Top);
		RequireOk(built);
		CHECK(ReadLine(built->Folder.View(), "source.txt") == "app two");
		CHECK(ReadLine(built->Folder.View(), "lib.txt") == "lib two");
		CHECK(InstallPancake(built->Folder.View(), installed_folder.View()).has_value());
		CHECK(ReadLine(installed_folder.View(), "source.txt") == "app two");
	}

	RequireOk(WithdrawPancake(test.App.Session, "app", "2.0"));
	update = CheckForPancakeUpdate(test.App.Session, "app", "2.0");
	RequireOk(update);
	CHECK(update->bAvailable);
	CHECK(update->Top.Version == "1.0");

	{
		const ClientResult<BuiltPancake> built = test.Build(update->Top);
		RequireOk(built);
		CHECK(ReadLine(built->Folder.View(), "source.txt") == "app one");
		CHECK(ReadLine(built->Folder.View(), "lib.txt") == "lib one");
	}
}

TEST_CASE("Pancake: a failed build keeps the last good one and says where its log is")
{
	PancakeTest test;

	if (!test.Start())
	{
		return;
	}

	Submit(test.Lib, {{"Lib.txt", "lib"}});
	Submit(test.App, {{"App.txt", "app"}, {kScriptName, kScript}, {"Pancake.cdf", MakeRecipe(kStep)}});
	const PancakeRecord good = Publish(test.App.Session, "1.0");
	RequireOk(test.Build(good));

	Submit(test.App, {{"Fail.txt", "x"}});
	const PancakeRecord failing = Publish(test.App.Session, "1.1");
	const ClientResult<BuiltPancake> failed = test.Build(failing);
	REQUIRE_FALSE(failed.has_value());
	CHECK(failed.error().Message().Contains("exited with 3"));
	CHECK(failed.error().Message().Contains("Build.log"));

	const ClientResult<BuiltPancake> kept = test.Build(good);
	RequireOk(kept);
	CHECK(kept->bAlreadyBuilt);
}

TEST_CASE("Pancake: a recipe that can't build says why")
{
	PancakeTest test;

	if (!test.Start())
	{
		return;
	}

	Submit(test.Lib, {{"Lib.txt", "lib"}});
	Submit(test.App, {{"App.txt", "app"}, {kScriptName, kScript}});
	const ClientResult<BuiltPancake> no_recipe = test.Build(Publish(test.App.Session, "1"));
	REQUIRE_FALSE(no_recipe.has_value());
	CHECK(no_recipe.error().Message().Contains("has no Pancake.cdf"));

	Submit(test.App, {{"Pancake.cdf", MakeRecipe("no-such-program-anywhere")}});
	CHECK_FALSE(test.Build(Publish(test.App.Session, "2")).has_value());

	Submit(test.App, {{"Pancake.cdf", MakeRecipe(kStep, "game = \"//Lib/Main\"")}});
	const ClientResult<BuiltPancake> own_folder = test.Build(Publish(test.App.Session, "3"));
	REQUIRE_FALSE(own_folder.has_value());
	CHECK(own_folder.error().Message().Contains("its own sources"));

	Submit(test.App, {{"Pancake.cdf", MakeRecipe(kStep, "lib = \"//Lib/Main\"", "missing.exe")}});
	const ClientResult<BuiltPancake> no_run = test.Build(Publish(test.App.Session, "4"));
	REQUIRE_FALSE(no_run.has_value());
	CHECK(no_run.error().Message().Contains("missing.exe"));

	Submit(test.App, {{"Pancake.cdf", MakeRecipe(kStep, "lib = \"//Nowhere/Main\"")}});
	CHECK_FALSE(test.Build(Publish(test.App.Session, "5")).has_value());

	Submit(test.App, {{"Pancake.cdf", MakeRecipe(kStep)}});
	const PancakeRecord last = Publish(test.App.Session, "6");
	const ClientResult<BuiltPancake> built = test.Build(last);
	RequireOk(built);
	CHECK_FALSE(*IsFileReadOnly(JoinPath(built->Folder.View(), "source.txt").View()));

	const String mine = test.Server.Sub("Mine/app/Sources/Game/Thesis.txt");
	WriteTestText(mine.View(), "years of work");
	BuildPancakeOptions elsewhere;
	elsewhere.WorkFolder = test.Server.Sub("Mine");
	CHECK_FALSE(BuildPancake(test.App.Session, last, elsewhere).has_value());
	CHECK(FileExists(mine.View()));
	CHECK(ReadLine(built->Folder.View(), "app.txt").View().StartsWith("6 at"));
}

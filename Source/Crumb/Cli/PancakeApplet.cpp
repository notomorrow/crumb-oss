// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/PancakeApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Cli/PancakeOutput.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/Pancake/BuildPancake.hpp>
#include <Crumb/Client/Pancake/InstallPancake.hpp>
#include <Crumb/Client/Pancake/PancakeRecipe.hpp>
#include <Crumb/Client/Pancake/Pancakes.hpp>
#include <Crumb/Common/Depot/PancakeSpec.hpp>

#include <utility>

namespace CR::Cli {

namespace {

constexpr StringView kPancakeUsage =
	"crumb pancake create <stack> -Stream //Depot/Main | "
	"crumb pancake stacks | "
	"crumb pancake publish <stack>@<version> [-Change <n>] [-Notes \"...\" | -NotesFile <file>] | "
	"crumb pancake list <stack> [-Max <n>] [-All] | "
	"crumb pancake show <stack>[@<version>] | "
	"crumb pancake withdraw <stack>@<version> [-Undo] | "
	"crumb pancake check <stack> -Have <version> | "
	"crumb pancake check -In <folder> | "
	"crumb pancake build <stack>[@<version>] [-Work <folder>] [-Rebuild] [-Wait <seconds>] | "
	"crumb pancake install <stack>[@<version>] -In <folder> [-Work <folder>] [-Rebuild] [-Wait <seconds>] [-Start] | "
	"crumb pancake update -In <folder> [-Work <folder>] [-Wait <seconds>] [-Start], "
	"each with [-Server host:port] [-Json]";

constexpr uint32 kListedNotesSize = 256;

Arg<String> gArgPancakeStream("PancakeApplet.Stream", "", "The stream a new stack releases, //Depot/Main");
Arg<String> gArgPancakeChange("PancakeApplet.Change", "", "The change to publish, the server's newest when empty");
Arg<String> gArgPancakeNotes("PancakeApplet.Notes", "", "What the pancake brings, its first line being its title");
Arg<String> gArgPancakeNotesFile("PancakeApplet.NotesFile", "", "A text file to read the notes from");
Arg<uint32> gArgPancakeMax("PancakeApplet.Max", 20, "The most pancakes to list, or 0 for all");
Arg<bool> gArgPancakeAll("PancakeApplet.All", false, "Lists withdrawn pancakes too");
Arg<bool> gArgPancakeUndo("PancakeApplet.Undo", false, "Puts a withdrawn pancake back");
Arg<String> gArgPancakeHave("PancakeApplet.Have", "", "The version to compare with the stack's top");
Arg<String> gArgPancakeIn("PancakeApplet.In", "", "The folder a pancake is installed in");
Arg<String> gArgPancakeWork("PancakeApplet.Work", "", "The folder to build in, a cache folder of the user's when empty");
Arg<bool> gArgPancakeRebuild("PancakeApplet.Rebuild", false, "Runs the steps again even when the pancake is already built");
Arg<uint32> gArgPancakeWait("PancakeApplet.Wait", 0, "Seconds to wait for another build, and for the folder to stop being in use");
Arg<bool> gArgPancakeStart("PancakeApplet.Start", false, "Starts the installed program afterwards");
Arg<String> gArgPancakeServer("PancakeApplet.Server", "", "The server, host:port, or the workspace's or only server when empty");
Arg<bool> gArgPancakeJson("PancakeApplet.Json", false, "Prints one JSON object per line");

Error MakeUsageError()
{
	return CR_MAKE_ERROR("Usage: {}", kPancakeUsage);
}

Result<String> MakeAbsoluteFolder(StringView folder)
{
	const String slashed = NormalizeSlashes(folder);

	if (IsAbsolutePath(slashed.View()))
	{
		return CollapseDotSegments(slashed.View());
	}

	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	return CollapseDotSegments(JoinPath(current.View(), slashed.View()).View());
}

Result<> WriteLine(const OutputLine& line)
{
	return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgPancakeJson.Get());
}

Result<> WritePancake(const PancakeRecord& pancake, StringView state, StringView installed_version = {})
{
	return gArgPancakeJson.Get()
			   ? WriteOutput(FormatPancakeJson(pancake, state, installed_version).View())
			   : WriteLine(DescribePancake(pancake, state));
}

Result<String> ReadNotes()
{
	if (gArgPancakeNotesFile.Get().IsEmpty())
	{
		return gArgPancakeNotes.Get();
	}

	if (!gArgPancakeNotes.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("Give the notes with -Notes or -NotesFile, not both");
	}

	CR_TRY_ASSIGN(const ByteBuffer bytes, ReadFileBytes(gArgPancakeNotesFile.Get().View()));

	return String(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()).Trimmed());
}

Result<PancakeSpec> ParseSpec(const Array<String>& words, bool needs_version)
{
	if (words.Size() != 2)
	{
		return MakeUsageError();
	}

	CR_TRY_ASSIGN(PancakeSpec spec, PancakeSpec::Parse(words[1].View()));

	if (needs_version && spec.Version.IsEmpty())
	{
		return CR_MAKE_ERROR("Name the version too, as in {}@1.0", spec.Stack);
	}

	return spec;
}

Result<InstalledPancake> LoadInstalled(StringView folder)
{
	CR_TRY_ASSIGN(Optional<InstalledPancake> installed, InstalledPancake::Load(folder));

	if (!installed.HasValue())
	{
		return CR_MAKE_ERROR("{} has no {}, so no pancake is installed there", folder, InstalledPancake::kFileName);
	}

	return std::move(*installed);
}

Result<Connection> ConnectForInstalled(const InstalledPancake& installed)
{
	const StringView server = gArgPancakeServer.Get().View();

	return OpenServerConnection(server.IsEmpty() ? installed.Server.View() : server);
}

Result<> RunCreate(const Array<String>& words)
{
	if (words.Size() != 2 || gArgPancakeStream.Get().IsEmpty())
	{
		return MakeUsageError();
	}

	CR_TRY(ValidateStackName(words[1].View()));
	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(
		const CreateStackResult created,
		FromClient(CreateStack(connection, words[1].View(), gArgPancakeStream.Get().View())));

	return WriteLine(DescribeStack(created.Stack, created.bCreated ? "created" : "exists"));
}

Result<> RunStacks(const Array<String>& words)
{
	if (words.Size() != 1)
	{
		return MakeUsageError();
	}

	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(const Array<StackRecord> stacks, FromClient(ListStacks(connection)));
	Array<OutputLine> lines;
	lines.Reserve(stacks.Size());

	for (const StackRecord& stack : stacks)
	{
		lines.PushBack(DescribeStack(stack, "stack"));
	}

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgPancakeJson.Get());
}

Result<> RunPublish(const Array<String>& words)
{
	CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, true));
	PublishPancakeOptions options;
	options.Stack = spec.Stack;
	options.Version = spec.Version;
	CR_TRY_ASSIGN(options.Notes, ReadNotes());

	if (!gArgPancakeChange.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Change, ParseChangeNumber(gArgPancakeChange.Get().View()));
	}

	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(const PublishPancakeResult published, FromClient(PublishPancake(connection, options)));
	const PancakeRecord& pancake = published.Pancake;
	const StringView state = published.bPublished ? "published" : pancake.bWithdrawn ? "withdrawn"
	                                                                                 : "exists";
	CR_TRY(WritePancake(pancake, state));

	CR_TRY_ASSIGN(const bool has_recipe, FromClient(HasPancakeRecipe(connection, pancake.Stream.View(), pancake.Change)));

	if (!has_recipe)
	{
		return WriteLine(OutputLine{String("warning"), spec.ToString(), Format("can't be built, as {}@{} has no {}", pancake.Stream, pancake.Change, PancakeRecipe::kFileName)});
	}

	return {};
}

Result<> RunList(const Array<String>& words)
{
	CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, false));

	if (!spec.Version.IsEmpty())
	{
		return MakeUsageError();
	}

	ListPancakesOptions options;
	options.Stack = spec.Stack;
	options.MaxPancakes = gArgPancakeMax.Get();
	options.NotesLimit = gArgPancakeJson.Get() ? 0 : kListedNotesSize;
	options.bIncludeWithdrawn = gArgPancakeAll.Get();

	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(const Array<PancakeRecord> pancakes, FromClient(ListPancakes(connection, options)));

	for (const PancakeRecord& pancake : pancakes)
	{
		CR_TRY(WritePancake(pancake, pancake.bWithdrawn ? "withdrawn" : "pancake"));
	}

	return {};
}

Result<> RunShow(const Array<String>& words)
{
	CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, false));
	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(const PancakeRecord pancake, FromClient(GetPancake(connection, spec.Stack.View(), spec.Version.View())));
	CR_TRY(WritePancake(pancake, pancake.bWithdrawn ? "withdrawn" : "pancake"));

	if (gArgPancakeJson.Get() || pancake.Notes.View().Trimmed().IsEmpty())
	{
		return {};
	}

	return WriteOutput(Format("\n{}\n", pancake.Notes.View().Trimmed()).View());
}

Result<> RunWithdraw(const Array<String>& words)
{
	CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, true));
	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(
		const PancakeRecord pancake,
		FromClient(WithdrawPancake(connection, spec.Stack.View(), spec.Version.View(), !gArgPancakeUndo.Get())));

	return WritePancake(pancake, pancake.bWithdrawn ? "withdrawn" : "pancake");
}

Result<> RunCheck(const Array<String>& words)
{
	const bool by_folder = !gArgPancakeIn.Get().IsEmpty();
	const bool by_version = !gArgPancakeHave.Get().IsEmpty();

	if (by_folder == by_version || words.Size() != (by_folder ? 1u : 2u))
	{
		return MakeUsageError();
	}

	String stack;
	String have = gArgPancakeHave.Get();
	Connection connection;

	if (by_folder)
	{
		CR_TRY_ASSIGN(const String folder, MakeAbsoluteFolder(gArgPancakeIn.Get().View()));
		CR_TRY_ASSIGN(const InstalledPancake installed, LoadInstalled(folder.View()));
		stack = installed.Stack;
		have = installed.Version;
		CR_TRY_ASSIGN(connection, ConnectForInstalled(installed));
	}
	else
	{
		CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, false));
		stack = spec.Stack;
		CR_TRY_ASSIGN(connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	}

	CR_TRY_ASSIGN(const PancakeUpdate update, FromClient(CheckForPancakeUpdate(connection, stack.View(), have.View())));

	return WritePancake(update.Top, update.bAvailable ? "update" : "current", have.View());
}

Result<BuiltPancake> Build(Connection& connection, const PancakeRecord& pancake, TaskSystem* tasks)
{
	BuildPancakeOptions options;
	options.WaitSeconds = gArgPancakeWait.Get();
	options.bRebuild = gArgPancakeRebuild.Get();
	options.Transfer.pTasks = tasks;
	options.OnProgress = [](EPancakeProgress kind, StringView text) -> Result<> {
		(void)WriteOutput(FormatPancakeProgress(kind, text, gArgPancakeJson.Get()).View());

		return {};
	};

	if (!gArgPancakeWork.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.WorkFolder, MakeAbsoluteFolder(gArgPancakeWork.Get().View()));
	}

	return FromClient(BuildPancake(connection, pancake, options));
}

bool IsInstalledRunning(StringView folder)
{
	const Result<InstalledPancake> installed = LoadInstalled(folder);

	return installed && !installed->Run.IsEmpty() && IsFileInUse(JoinPath(folder, installed->Run.View()).View());
}

Result<> StartInstalled(StringView folder)
{
	CR_TRY_ASSIGN(const InstalledPancake installed, LoadInstalled(folder));

	if (installed.Run.IsEmpty())
	{
		return CR_MAKE_ERROR("{} names no Run program to start", PancakeRecipe::kFileName);
	}

	CR_TRY(SetCurrentFolder(folder));

	return LaunchProcess(JoinPath(folder, installed.Run.View()).View());
}

Result<> BuildAndInstall(Connection& connection, const PancakeRecord& pancake, StringView folder, TaskSystem* tasks)
{
	CR_TRY(CheckInstallFolder(folder, pancake.Stack.View()));
	CR_TRY_ASSIGN(const BuiltPancake built, Build(connection, pancake, tasks));
	(void)WriteLine(DescribeBuiltPancake(built));

	CR_TRY(SetCurrentFolder(built.Folder.View()));
	CR_TRY_ASSIGN(const InstallPancakeResult installed, InstallPancake(built.Folder.View(), folder, gArgPancakeWait.Get()));
	const Array<OutputLine> lines = DescribeInstalledPancake(installed, folder);
	(void)WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgPancakeJson.Get());

	return {};
}

Result<> RunBuild(const Array<String>& words, TaskSystem* tasks)
{
	CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, false));
	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(const PancakeRecord pancake, FromClient(GetPancake(connection, spec.Stack.View(), spec.Version.View())));
	CR_TRY_ASSIGN(const BuiltPancake built, Build(connection, pancake, tasks));

	return WriteLine(DescribeBuiltPancake(built));
}

Result<> RunInstall(const Array<String>& words, TaskSystem* tasks)
{
	if (gArgPancakeIn.Get().IsEmpty())
	{
		return MakeUsageError();
	}

	CR_TRY_ASSIGN(const PancakeSpec spec, ParseSpec(words, false));
	CR_TRY_ASSIGN(const String folder, MakeAbsoluteFolder(gArgPancakeIn.Get().View()));
	CR_TRY_ASSIGN(Connection connection, OpenServerConnection(gArgPancakeServer.Get().View()));
	CR_TRY_ASSIGN(const PancakeRecord pancake, FromClient(GetPancake(connection, spec.Stack.View(), spec.Version.View())));
	CR_TRY(BuildAndInstall(connection, pancake, folder.View(), tasks));

	return gArgPancakeStart.Get() ? StartInstalled(folder.View()) : Result<>();
}

Result<> UpdateFolder(StringView folder, TaskSystem* tasks)
{
	CR_TRY_ASSIGN(const InstalledPancake installed, LoadInstalled(folder));
	CR_TRY_ASSIGN(Connection connection, ConnectForInstalled(installed));
	CR_TRY_ASSIGN(
		const PancakeUpdate update,
		FromClient(CheckForPancakeUpdate(connection, installed.Stack.View(), installed.Version.View())));

	if (!update.bAvailable)
	{
		(void)WritePancake(update.Top, "current", installed.Version.View());

		return {};
	}

	(void)WritePancake(update.Top, "update", installed.Version.View());

	return BuildAndInstall(connection, update.Top, folder, tasks);
}

Result<> RunUpdate(const Array<String>& words, TaskSystem* tasks)
{
	if (words.Size() != 1 || gArgPancakeIn.Get().IsEmpty())
	{
		return MakeUsageError();
	}

	CR_TRY_ASSIGN(const String folder, MakeAbsoluteFolder(gArgPancakeIn.Get().View()));
	Result<> updated = UpdateFolder(folder.View(), tasks);

	if (!gArgPancakeStart.Get())
	{
		return updated;
	}

	if (!updated && IsInstalledRunning(folder.View()))
	{
		return updated;
	}

	Result<> started = StartInstalled(folder.View());

	return updated ? started : updated;
}

} // namespace

Result<void> PancakeApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.IsEmpty())
	{
		return MakeUsageError();
	}

	const StringView verb = words[0].View();

	if (EqualsIgnoreAsciiCase(verb, "create"))
	{
		return RunCreate(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "stacks"))
	{
		return RunStacks(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "publish"))
	{
		return RunPublish(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "list"))
	{
		return RunList(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "show"))
	{
		return RunShow(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "withdraw"))
	{
		return RunWithdraw(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "check"))
	{
		return RunCheck(words);
	}

	if (EqualsIgnoreAsciiCase(verb, "build"))
	{
		return RunBuild(words, GetTaskSystem());
	}

	if (EqualsIgnoreAsciiCase(verb, "install"))
	{
		return RunInstall(words, GetTaskSystem());
	}

	if (EqualsIgnoreAsciiCase(verb, "update"))
	{
		return RunUpdate(words, GetTaskSystem());
	}

	return MakeUsageError();
}

CR_DEFINE_APPLET(PancakeApplet)

} // namespace CR::Cli

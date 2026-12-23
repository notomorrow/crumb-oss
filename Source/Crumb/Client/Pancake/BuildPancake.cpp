// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/BuildPancake.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Time.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/ExpandCommand.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/Pancake/PancakeFolder.hpp>
#include <Crumb/Client/Pancake/PancakeRecipe.hpp>
#include <Crumb/Client/SyncFiles.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Protocol/PancakeMessages.hpp>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace CR {

using namespace PancakeDetail;

namespace {

constexpr StringView kLockName = "Build.lock";
constexpr uint32 kLockPollMilliseconds = 250;
constexpr size_t kMaxRepairedFilesPerSync = 512;

String ReadEnvironmentText(StringView name)
{
#if CR_PLATFORM_WINDOWS
	char* value = nullptr;
	size_t length = 0;
	String text;

	if (_dupenv_s(&value, &length, String(name).CStr()) == 0 && value != nullptr)
	{
		text = StringView(value);
		std::free(value);
	}

	return text;
#else
	const char* value = std::getenv(String(name).CStr());

	return value == nullptr ? String() : String(StringView(value));
#endif
}

Result<> Report(const BuildPancakeOptions& options, EPancakeProgress kind, StringView text)
{
	return options.OnProgress ? options.OnProgress(kind, text) : Result<>();
}

Result<> CheckOwnStackFolder(StringView folder)
{
	Array<FolderEntry> entries;
	CR_TRY(ListFolder(folder, entries));

	if (!entries.IsEmpty() && !FileExists(JoinPath(folder, kLockName).View()))
	{
		return CR_MAKE_ERROR("{} holds files Pancake didn't put there. Name another folder to build in", folder);
	}

	return {};
}

Result<FileLock> LockStackFolder(StringView folder, StringView stack, const BuildPancakeOptions& options)
{
	const String path = JoinPath(folder, kLockName);
	const uint64 start = NowMilliseconds();
	bool reported = false;

	while (true)
	{
		CR_TRY_ASSIGN(Optional<FileLock> lock, FileLock::TryAcquire(path.View()));

		if (lock.HasValue())
		{
			return std::move(*lock);
		}

		if (NowMilliseconds() - start >= uint64(options.WaitSeconds) * 1000)
		{
			return CR_MAKE_ERROR("Another build of {} is running in {}", stack, folder);
		}

		if (!reported)
		{
			CR_TRY(Report(options, EPancakeProgress::Wait, Format("for another build of {}", stack).View()));
			reported = true;
		}

		ThreadSleep(kLockPollMilliseconds);
	}
}

Result<Workspace> OpenSourceWorkspace(StringView folder, StringView server, StringView stream, StringView name)
{
	if (FolderExists(folder))
	{
		Result<Workspace> existing = Workspace::Open(folder);

		if (existing && existing->GetConfig().Server.View() == server && existing->GetConfig().Stream.View() == stream)
		{
			return existing;
		}

		CR_TRY(RemoveFolder(folder));
	}

	WorkspaceConfig config;
	config.Server = server;
	config.Name = name;
	config.Stream = stream;
	CR_TRY(config.View.AddLine("..."));

	return Workspace::Create(folder, config);
}

ClientResult<Array<String>> FindFilesToRepair(Workspace& workspace, Connection& connection, const SyncOptions& sync)
{
	StatusOptions status;
	status.bFindMoves = false;
	status.pTasks = sync.Transfer.pTasks;
	CR_TRY_ASSIGN(const WorkspaceScan scan, GetStatus(workspace, nullptr, status));
	HashSet<String> seen;
	Array<String> repairs;

	for (const WorkspaceFileStatus& file : scan.Files)
	{
		const bool changed = file.State == EWorkspaceFileState::Hijacked || file.State == EWorkspaceFileState::Missing;

		if (changed && seen.Insert(FoldPathCase(file.StreamPath.View())))
		{
			repairs.PushBack(file.StreamPath);
		}
	}

	SyncOptions preview;
	preview.Target = sync.Target;
	preview.bPreview = true;
	CR_TRY_ASSIGN(const SyncFilesResult planned, SyncFiles(workspace, connection, nullptr, preview));

	for (const SyncFileAction& file : planned.Files)
	{
		if (file.Action == ESyncAction::Blocked && seen.Insert(FoldPathCase(file.StreamPath.View())))
		{
			repairs.PushBack(file.StreamPath);
		}
	}

	return repairs;
}

ClientResult<> FetchSources(
	Connection& connection,
	StringView folder,
	StringView stream,
	ChangeId change,
	const BuildPancakeOptions& options)
{
	CR_TRY(Report(options, EPancakeProgress::Fetch, Format("{}@{}", stream, change).View()));
	CR_TRY_ASSIGN(Workspace workspace, OpenSourceWorkspace(folder, connection.GetServer(), stream, FileNameOf(folder)));

	SyncOptions sync;
	sync.Target = change;
	sync.bAllowMassDelete = true;
	sync.Transfer = options.Transfer;

	CR_TRY_ASSIGN(const Array<String> repairs, FindFilesToRepair(workspace, connection, sync));

	for (size_t start = 0; start < repairs.Size(); start += kMaxRepairedFilesPerSync)
	{
		SyncOptions repair;
		repair.Target = change;
		repair.bForce = true;
		repair.bAllowMassDelete = true;
		repair.Transfer = options.Transfer;
		repair.CurrentFolder = workspace.GetRoot();
		repair.Paths = Span<const String>(repairs.Data() + start, std::min(kMaxRepairedFilesPerSync, repairs.Size() - start));
		CR_TRY(SyncFiles(workspace, connection, nullptr, repair));
	}

	CR_TRY(SyncFiles(workspace, connection, nullptr, sync));

	return {};
}

Result<> RunStep(
	StringView step,
	Span<const CommandPlaceholder> placeholders,
	StringView source_folder,
	File& log,
	const BuildPancakeOptions& options)
{
	CR_TRY_ASSIGN(const Array<String> words, ExpandCommand(step, placeholders));
	const bool relative = words[0].View().Contains("/") || words[0].View().Contains("\\");
	const String program = relative && !IsAbsolutePath(words[0].View())
	                           ? JoinPath(source_folder, NormalizeSlashes(words[0].View()).View())
	                           : words[0];

	String shown;

	for (const String& word : words)
	{
		shown.Append(shown.IsEmpty() ? "" : " ");
		shown.Append(word.View());
	}

	CR_TRY(Report(options, EPancakeProgress::Step, shown.View()));
	CR_TRY(log.Write(Format("> {}\n", shown).View()));
	CR_TRY_ASSIGN(
		ChildProcess process,
		ChildProcess::Start(program.View(), Span<const String>(words.Data() + 1, words.Size() - 1), source_folder));

	String line;

	while (process.ReadLine(line))
	{
		CR_TRY(log.Write(Format("{}\n", line).View()));
		CR_TRY(Report(options, EPancakeProgress::Output, line.View()));
	}

	CR_TRY_ASSIGN(const int32 exit, process.Wait());

	if (exit != 0)
	{
		CR_TRY(log.Write(Format("> exited with {}\n", exit).View()));

		return CR_MAKE_ERROR("The step '{}' exited with {}", shown, exit);
	}

	return {};
}

Result<> RunSteps(
	const PancakeBuildRecipe& recipe,
	const PancakeRecord& pancake,
	StringView source_folder,
	StringView log_path,
	const BuildPancakeOptions& options)
{
	const String number = Format("{}", pancake.Number);
	const String change = Format("{}", pancake.Change);
	const CommandPlaceholder placeholders[] = {
		{"{Stack}", pancake.Stack.View()},
		{"{Version}", pancake.Version.View()},
		{"{Number}", number.View()},
		{"{Change}", change.View()}};

	File log;
	CR_TRY(log.Open(log_path, File::EModType::Write, File::EDataType::Binary));
	Result<> ran;

	for (const String& step : recipe.Steps)
	{
		ran = RunStep(step.View(), placeholders, source_folder, log, options);

		if (!ran)
		{
			break;
		}
	}

	Result<> closed = log.Close();

	if (!ran)
	{
		return CR_MAKE_ERROR("{}. The whole output is in {}", ran.error().Message(), log_path);
	}

	return closed;
}

Result<> KeepOutput(const PancakeBuildRecipe& recipe, StringView source_folder, InstalledPancake pancake, StringView stage_folder)
{
	const String output = JoinPath(source_folder, recipe.Output.View());
	const String incoming = Format("{}.new", stage_folder);
	CR_TRY(RemoveFolder(incoming.View()));
	CR_TRY(CreateFolders(incoming.View()));

	if (FolderExists(output.View()))
	{
		CR_TRY(CopyFolder(output.View(), incoming.View()));
	}

	CR_TRY_ASSIGN(PancakeFolderContent content, ListPancakeFolder(incoming.View()));

	if (content.Files.IsEmpty())
	{
		return CR_MAKE_ERROR("The steps left nothing in {}, the recipe's Output", output);
	}

	if (!recipe.Run.IsEmpty() && !FileExists(JoinPath(incoming.View(), recipe.Run.View()).View()))
	{
		return CR_MAKE_ERROR("The steps left no {} in {}, which the recipe names as Run", recipe.Run, output);
	}

	for (const String& file : content.Files)
	{
		const String path = JoinPath(incoming.View(), file.View());

		if (!IsLink(path.View()))
		{
			CR_TRY(SetFileReadOnly(path.View(), false));
		}
	}

	pancake.Files = std::move(content.Files);
	CR_TRY(pancake.Save(incoming.View()));
	CR_TRY(RemoveFolder(stage_folder));

	return RenameFile(incoming.View(), stage_folder);
}

} // namespace

Result<String> GetDefaultPancakeFolder()
{
	const String chosen = NormalizeSlashes(ReadEnvironmentText(kPancakeFolderVariable).View());

	if (!chosen.IsEmpty())
	{
		return chosen;
	}

	CR_TRY_ASSIGN(const String cache, GetUserCacheFolder());

	return JoinPath(cache.View(), "Crumb/Pancakes");
}

ClientResult<BuiltPancake> BuildPancake(Connection& connection, const PancakeRecord& pancake, const BuildPancakeOptions& options)
{
	String work = options.WorkFolder;

	if (work.IsEmpty())
	{
		CR_TRY_ASSIGN(work, GetDefaultPancakeFolder());
	}

	const String stack_folder = JoinPath(work.View(), pancake.Stack.View());
	CR_TRY(CreateFolders(stack_folder.View()));
	CR_TRY(CheckOwnStackFolder(stack_folder.View()));

	BuiltPancake built;
	built.Folder = JoinPath(stack_folder.View(), "Output");
	built.LogPath = JoinPath(stack_folder.View(), "Build.log");
	CR_TRY_ASSIGN(built.Lock, LockStackFolder(stack_folder.View(), pancake.Stack.View(), options));

	built.Pancake.Server = connection.GetServer();
	built.Pancake.Stack = pancake.Stack;
	built.Pancake.Version = pancake.Version;
	built.Pancake.Number = pancake.Number;
	built.Pancake.Change = pancake.Change;

	if (!options.bRebuild)
	{
		Result<Optional<InstalledPancake>> kept = InstalledPancake::Load(built.Folder.View());

		if (kept && kept->HasValue() && (*kept)->IsSamePancake(built.Pancake))
		{
			built.Pancake = std::move(**kept);
			built.bAlreadyBuilt = true;

			return built;
		}
	}

	const String sources = JoinPath(stack_folder.View(), "Sources");
	const StringView depot = pancake.Stream.View().Substring(2, pancake.Stream.View().Substring(2).Find('/'));
	const String source_folder = JoinPath(sources.View(), depot);
	CR_TRY(FetchSources(connection, source_folder.View(), pancake.Stream.View(), pancake.Change, options));

	const String recipe_path = JoinPath(source_folder.View(), PancakeRecipe::kFileName);

	if (!FileExists(recipe_path.View()))
	{
		return RemoteError(CR_MAKE_ERROR(
			"{}@{} has no {} at its root, so it can't be built",
			pancake.Stream,
			pancake.Change,
			PancakeRecipe::kFileName));
	}

	CR_TRY_ASSIGN(const PancakeRecipe recipe, PancakeRecipe::Load(recipe_path.View()));
	CR_TRY_ASSIGN(const PancakeBuildRecipe build, recipe.GetForThisPlatform());

	for (const PancakeNeed& need : recipe.Needs)
	{
		if (EqualsIgnoreAsciiCase(need.Folder.View(), depot))
		{
			return RemoteError(CR_MAKE_ERROR("{} needs {} in {}, which is the folder of its own sources", pancake.Stack, need.Stream, need.Folder));
		}

		CR_TRY(FetchSources(
			connection,
			JoinPath(sources.View(), need.Folder.View()).View(),
			need.Stream.View(),
			need.Change.HasValue() ? *need.Change : pancake.Change,
			options));
	}

	CR_TRY(RunSteps(build, pancake, source_folder.View(), built.LogPath.View(), options));
	built.Pancake.Run = build.Run;
	CR_TRY(KeepOutput(build, source_folder.View(), built.Pancake, built.Folder.View()));
	CR_TRY_ASSIGN(Optional<InstalledPancake> kept, InstalledPancake::Load(built.Folder.View()));

	if (kept.HasValue())
	{
		built.Pancake = std::move(*kept);
	}

	return built;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Pancake/InstallPancake.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Containers/HashSet.hpp>
#include <Core/Format.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Process.hpp>
#include <Core/Threads/Thread.hpp>
#include <Core/Time.hpp>
#include <Crumb/Client/Pancake/PancakeFolder.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <algorithm>
#include <utility>

namespace CR {

using namespace PancakeDetail;

namespace {

constexpr uint32 kSwapPollMilliseconds = 100;
constexpr uint64 kMinSwapWaitMilliseconds = 500;

String MakeFileKey(StringView path)
{
#if CR_PLATFORM_LINUX
	return String(path);
#else
	return FoldPathCase(path);
#endif
}

struct SortedFiles
{
	Array<String> Installed;
	Array<String> Others;
	Array<String> EmptyFolders;
	bool bHasPancake = false;
};

Result<SortedFiles> SortFiles(StringView folder)
{
	CR_TRY_ASSIGN(const Optional<InstalledPancake> pancake, InstalledPancake::Load(folder));
	CR_TRY_ASSIGN(PancakeFolderContent content, ListPancakeFolder(folder));
	HashSet<String> installed;

	if (pancake.HasValue())
	{
		for (const String& file : pancake->Files)
		{
			installed.Insert(MakeFileKey(file.View()));
		}
	}

	SortedFiles sorted;
	sorted.bHasPancake = pancake.HasValue();
	sorted.EmptyFolders = std::move(content.EmptyFolders);

	for (String& file : content.Files)
	{
		const bool own = installed.Contains(MakeFileKey(file.View()));
		(own ? sorted.Installed : sorted.Others).PushBack(std::move(file));
	}

	return sorted;
}

Result<> RemovePancakeFolder(StringView folder)
{
	if (!FolderExists(folder))
	{
		return {};
	}

	CR_TRY_ASSIGN(const SortedFiles files, SortFiles(folder));

	if (!files.Others.IsEmpty() || (!files.bHasPancake && !files.EmptyFolders.IsEmpty()))
	{
		return CR_MAKE_ERROR("{} is in the way, and holds files Pancake didn't put there", folder);
	}

	for (const String& file : files.Installed)
	{
		const String path = JoinPath(folder, file.View());

		if (!IsLink(path.View()))
		{
			CR_TRY(SetFileReadOnly(path.View(), false));
		}

		if (!RemoveFile(path.View()))
		{
			return CR_MAKE_ERROR("Can't remove {}", path);
		}
	}

	return RemoveFolder(folder);
}

String FindFreePath(StringView path)
{
	String free(path);

	for (uint32 number = 1; FileExists(free.View()) || FolderExists(free.View()) || IsLink(free.View()); ++number)
	{
		free = number == 1 ? Format("{}.old", path) : Format("{}.old{}", path, number);
	}

	return free;
}

Result<uint64> CarryOverFiles(StringView from, StringView to)
{
	CR_TRY_ASSIGN(const SortedFiles files, SortFiles(from));

	for (const String& file : files.Others)
	{
		const String target = FindFreePath(JoinPath(to, file.View()).View());
		CR_TRY(CreateFolders(FolderOf(target.View())));
		CR_TRY(MoveWithoutReplacing(JoinPath(from, file.View()).View(), target.View()));
	}

	for (const String& folder : files.EmptyFolders)
	{
		CR_TRY(CreateFolders(JoinPath(to, folder.View()).View()));
	}

	return uint64(files.Others.Size());
}

Result<> MoveUnusedFolder(const InstalledPancake& installed, StringView from, StringView to)
{
	for (const String& file : installed.Files)
	{
		if (IsFileInUse(JoinPath(from, file.View()).View()))
		{
			return CR_MAKE_ERROR("{} is in use", file);
		}
	}

	return RenameFile(from, to);
}

Result<> WaitAndMoveFolder(StringView from, StringView to, uint32 wait_seconds)
{
	CR_TRY_ASSIGN(const Optional<InstalledPancake> installed, InstalledPancake::Load(from));
	const uint64 wait = std::max(uint64(wait_seconds) * 1000, kMinSwapWaitMilliseconds);
	const uint64 start = NowMilliseconds();

	while (true)
	{
		Result<> moved = MoveUnusedFolder(installed.HasValue() ? *installed : InstalledPancake(), from, to);

		if (moved)
		{
			return {};
		}

		if (NowMilliseconds() - start >= wait)
		{
			return CR_MAKE_ERROR("{} can't be replaced while a program uses it: {}", from, moved.error().Message());
		}

		ThreadSleep(kSwapPollMilliseconds);
	}
}

Result<> CheckNotRunningInside(StringView folder)
{
#if CR_PLATFORM_WINDOWS
	CR_TRY_ASSIGN(const String program, GetExecutablePath());

	if (IsPathInsideFolder(program.View(), folder))
	{
		return CR_MAKE_ERROR("{} runs from inside {}, so it can't replace that folder. Run a copy from somewhere else", program, folder);
	}
#else
	(void)folder;
#endif

	return {};
}

} // namespace

Result<> CheckInstallFolder(StringView folder, StringView stack)
{
	if (!IsAbsolutePath(folder))
	{
		return CR_MAKE_ERROR("{} is not an absolute path", folder);
	}

	if (FileExists(folder))
	{
		return CR_MAKE_ERROR("{} is a file, not a folder", folder);
	}

	if (IsLink(folder))
	{
		return CR_MAKE_ERROR("{} is a link. Name the folder it leads to", folder);
	}

	CR_TRY(CheckNotRunningInside(folder));

	if (!FolderExists(folder))
	{
		return {};
	}

	CR_TRY_ASSIGN(const Optional<InstalledPancake> installed, InstalledPancake::Load(folder));

	if (installed.HasValue())
	{
		if (!EqualsIgnoreAsciiCase(installed->Stack.View(), stack))
		{
			return CR_MAKE_ERROR("{} holds a pancake of {}, not of {}", folder, installed->Stack, stack);
		}

		return {};
	}

	Array<FolderEntry> entries;
	CR_TRY(ListFolder(folder, entries));

	if (!entries.IsEmpty())
	{
		return CR_MAKE_ERROR("{} holds files but no pancake. Install into a new or an empty folder", folder);
	}

	return {};
}

Result<InstallPancakeResult> InstallPancake(StringView built_folder, StringView folder, uint32 wait_seconds)
{
	const StringView target = folder.EndsWith("/") ? folder.Substring(0, folder.Size() - 1) : folder;
	const String incoming = Format("{}.pancake-new", target);
	const String outgoing = Format("{}.pancake-old", target);

	CR_TRY_ASSIGN(Optional<InstalledPancake> built, InstalledPancake::Load(built_folder));

	if (!built.HasValue())
	{
		return CR_MAKE_ERROR("{} holds no built pancake", built_folder);
	}

	if (FolderExists(outgoing.View()) && !FolderExists(target))
	{
		CR_TRY(RenameFile(outgoing.View(), target));
	}

	CR_TRY(CheckInstallFolder(target, built->Stack.View()));
	InstallPancakeResult result;

	if (FolderExists(outgoing.View()))
	{
		CR_TRY_ASSIGN(result.NumCarriedOver, CarryOverFiles(outgoing.View(), target));
		CR_TRY(RemovePancakeFolder(outgoing.View()));
	}

	CR_TRY(RemovePancakeFolder(incoming.View()));
	CR_TRY(CreateFolders(incoming.View()));
	CR_TRY(built->Save(incoming.View()));
	CR_TRY(CopyFolder(built_folder, incoming.View()));

	const bool replaces = FolderExists(target);

	if (replaces)
	{
		if (Result<> moved = WaitAndMoveFolder(target, outgoing.View(), wait_seconds); !moved)
		{
			(void)RemoveFolder(incoming.View());

			return moved.error();
		}
	}

	if (Result<> placed = RenameFile(incoming.View(), target); !placed)
	{
		if (replaces)
		{
			CR_TRY(RenameFile(outgoing.View(), target));
		}

		return placed.error();
	}

	result.Pancake = std::move(*built);

	if (replaces)
	{
		const Result<uint64> carried = CarryOverFiles(outgoing.View(), target);

		if (carried)
		{
			result.NumCarriedOver += *carried;
		}

		if (!carried || !RemovePancakeFolder(outgoing.View()))
		{
			result.LeftBehind = outgoing;
		}
	}

	return result;
}

} // namespace CR

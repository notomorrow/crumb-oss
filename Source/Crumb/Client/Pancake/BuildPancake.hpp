// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/IO/FileLock.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Pancake/InstalledPancake.hpp>
#include <Crumb/Client/Transfer.hpp>

namespace CR {

class Connection;
struct PancakeRecord;

inline constexpr StringView kPancakeFolderVariable = "CRUMB_PANCAKE_FOLDER";

enum class EPancakeProgress : uint8
{
	Wait,
	Fetch,
	Step,
	Output,
};

struct BuildPancakeOptions
{
	String WorkFolder;
	uint32 WaitSeconds = 0;
	bool bRebuild = false;
	TransferOptions Transfer;
	Function<Result<>(EPancakeProgress kind, StringView text)> OnProgress;
};

struct BuiltPancake
{
	InstalledPancake Pancake;
	String Folder;
	String LogPath;
	bool bAlreadyBuilt = false;
	FileLock Lock;
};

Result<String> GetDefaultPancakeFolder();

ClientResult<BuiltPancake> BuildPancake(Connection& connection, const PancakeRecord& pancake, const BuildPancakeOptions& options);

} // namespace CR

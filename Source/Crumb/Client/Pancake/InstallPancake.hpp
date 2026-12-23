// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/Pancake/InstalledPancake.hpp>

namespace CR {

struct InstallPancakeResult
{
	InstalledPancake Pancake;
	uint64 NumCarriedOver = 0;
	String LeftBehind;
};

Result<> CheckInstallFolder(StringView folder, StringView stack);

Result<InstallPancakeResult> InstallPancake(StringView built_folder, StringView folder, uint32 wait_seconds = 0);

} // namespace CR

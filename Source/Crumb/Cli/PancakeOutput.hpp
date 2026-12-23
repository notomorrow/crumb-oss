// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Crumb/Cli/CliOutput.hpp>
#include <Crumb/Client/Pancake/BuildPancake.hpp>
#include <Crumb/Client/Pancake/InstallPancake.hpp>
#include <Crumb/Common/Protocol/PancakeMessages.hpp>

namespace CR::Cli {

OutputLine DescribeStack(const StackRecord& stack, StringView state);

OutputLine DescribePancake(const PancakeRecord& pancake, StringView state);

String FormatPancakeJson(const PancakeRecord& pancake, StringView state, StringView installed_version = {});

String FormatPancakeProgress(EPancakeProgress kind, StringView text, bool json);

OutputLine DescribeBuiltPancake(const BuiltPancake& built);

Array<OutputLine> DescribeInstalledPancake(const InstallPancakeResult& installed, StringView folder);

} // namespace CR::Cli

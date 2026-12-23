// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

namespace CR {

class Depot;

namespace Daemon {

Result<> OpenRootDepot(Depot& depot, StringView root, StringView command);

Result<StringView> GetPositionalWord(size_t index, StringView usage);
Result<> CheckPositionalWordCount(size_t expected, StringView usage);

String FormatDaemonBytes(uint64 bytes);
String FormatDaemonDuration(uint64 seconds);

} // namespace Daemon

} // namespace CR

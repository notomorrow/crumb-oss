// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {

class Depot;

inline constexpr StringView kServerChunksFolder = "Chunks";
inline constexpr uint64 kIssuedTokenSeconds = 365ull * 24 * 60 * 60;

String GetServerChunksFolder(StringView root);

Result<String> IssueUserToken(Depot& depot, StringView user_name);

} // namespace CR

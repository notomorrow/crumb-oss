// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

inline constexpr StringView kCrumbVersion = "0.1.0";
inline constexpr uint32 kProtocolVersion = 1;

String FormatVersionLine(StringView program_name);

} // namespace CR

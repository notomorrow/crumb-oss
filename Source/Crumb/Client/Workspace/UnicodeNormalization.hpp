// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>

namespace CR {

bool IsAsciiText(StringView text);

String NormalizeToNfc(StringView text);

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(EResolveType, uint8, None = 0, Merged = 1, Theirs = 2, Yours = 3, Markers = 4, Edited = 5);

} // namespace CR

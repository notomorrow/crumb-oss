// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Types.hpp>

namespace CR {

inline constexpr size_t kTextNullScanSize = 64 * 1024;

bool IsTextContent(ConstByteView bytes, bool is_prefix = false);

} // namespace CR

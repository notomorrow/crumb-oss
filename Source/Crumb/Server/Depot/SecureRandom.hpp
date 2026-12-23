// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Result.hpp>

namespace CR {

Result<> FillSecureRandom(ByteView bytes);

} // namespace CR

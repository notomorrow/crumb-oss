// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Logging/LogChannel.hpp>

namespace CR {

inline LogChannel<> gLogCore{"Core"};
inline LogChannel<> gLogConfig{"Config", &gLogCore};

} // namespace CR

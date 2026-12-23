// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Reflection/Enum.hpp>
#include <Core/Types.hpp>

namespace CR {

CR_DECLARE_ENUM_TYPED(ELogLevel, uint8, Off, Error, Warning, Info, Verbose, Debug);

class Logger;
class LogChannelBase;

Logger& GetLogger();

} // namespace CR

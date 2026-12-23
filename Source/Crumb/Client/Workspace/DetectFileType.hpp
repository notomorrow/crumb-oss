// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

Result<EFileTypeBase> DetectFileTypeBase(StringView path);

} // namespace CR

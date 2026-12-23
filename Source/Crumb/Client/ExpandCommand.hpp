// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

namespace CR {

struct CommandPlaceholder
{
	StringView Name;
	StringView Value;
};

Result<Array<String>> ExpandCommand(StringView command, Span<const CommandPlaceholder> placeholders);

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Text/DiffText.hpp>

namespace CR {

struct UnifiedDiffSettings
{
	StringView BaseLabel = "base";
	StringView OtherLabel = "other";
	size_t ContextLines = 3;
};

String FormatUnifiedDiff(
	StringView base,
	StringView other,
	Span<const DiffEdit> edits,
	const UnifiedDiffSettings& settings = {});

} // namespace CR

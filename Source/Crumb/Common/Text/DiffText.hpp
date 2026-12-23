// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

struct DiffEdit
{
	size_t BaseStart = 0;
	size_t BaseCount = 0;
	size_t OtherStart = 0;
	size_t OtherCount = 0;

	bool operator==(const DiffEdit& other) const = default;
};

struct DiffSettings
{
	bool bIgnoreLineEndingStyle = true;
	bool bMinimal = false;
	size_t MaxCost = 0;
};

Array<DiffEdit> DiffText(StringView base, StringView other, const DiffSettings& settings = {});

Array<DiffEdit> DiffLines(
	Span<const uint32> base,
	Span<const uint32> other,
	size_t id_count,
	const DiffSettings& settings = {});

} // namespace CR

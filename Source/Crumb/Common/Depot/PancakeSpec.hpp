// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {

inline constexpr size_t kMaxPancakeNameSize = 64;

Result<> ValidateStackName(StringView name);

Result<> ValidatePancakeVersion(StringView version);

struct PancakeSpec
{
	String Stack;
	String Version;

	static Result<PancakeSpec> Parse(StringView text);

	String ToString() const;
};

} // namespace CR

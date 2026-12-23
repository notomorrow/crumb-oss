// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Crumb/Common/Depot/PathPattern.hpp>

namespace CR {

struct IgnoreRule
{
	PathPattern Pattern;
	bool bAnyFolder = false;
	bool bNegated = false;
};

class IgnoreRules
{
public:
	IgnoreRules() = default;

	static Result<IgnoreRules> Parse(StringView text, StringView file_name);
	static Result<IgnoreRules> Load(StringView path);

	Result<> AddLine(StringView line);

	bool IsIgnored(StringView stream_path) const;
	bool IsIgnoredFolded(StringView folded_path) const;

	bool IgnoresFolderFolded(StringView folded_folder) const;

	CR_FORCEINLINE const Array<IgnoreRule>& Rules() const
	{
		return mRules;
	}

private:
	Array<IgnoreRule> mRules;
};

} // namespace CR

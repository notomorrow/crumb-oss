// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

namespace CR {

class DepotPath;

class PathPattern
{
public:
	PathPattern() = default;

	static Result<PathPattern> Parse(StringView text);

	CR_FORCEINLINE StringView View() const
	{
		return mText.View();
	}

	CR_FORCEINLINE bool IsDepotPattern() const
	{
		return mbDepot;
	}

	CR_FORCEINLINE bool IsExact() const
	{
		return mFirstWildcard == kInvalidIndex;
	}

	CR_FORCEINLINE StringView FoldedExactPath() const
	{
		return mCompiled.View();
	}

	bool Matches(StringView path) const;

	bool Matches(const DepotPath& path) const;

	bool MatchesFolded(StringView folded_path) const;

private:
	String mText;

	String mCompiled;

	size_t mFirstWildcard = kInvalidIndex;
	size_t mLastWildcard = kInvalidIndex;

	bool mbDepot = false;
};

} // namespace CR

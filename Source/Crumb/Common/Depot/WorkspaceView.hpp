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
#include <Crumb/Common/Depot/PathPattern.hpp>

namespace CR {

class DepotPath;

struct WorkspaceViewLine
{
	PathPattern Pattern;
	bool bExclude = false;
};

class WorkspaceView
{
public:
	WorkspaceView() = default;

	static Result<WorkspaceView> Parse(Span<const StringView> lines);

	Result<> AddLine(StringView line);

	bool Includes(StringView stream_path) const;

	bool IncludesFolded(StringView folded_stream_path) const;

	bool Includes(const DepotPath& path) const;

	CR_FORCEINLINE const Array<WorkspaceViewLine>& Lines() const
	{
		return mLines;
	}

	String FormatLine(size_t index) const;

private:
	Array<WorkspaceViewLine> mLines;
};

} // namespace CR

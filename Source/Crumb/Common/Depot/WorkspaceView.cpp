// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Depot/WorkspaceView.hpp>

#include <Core/Format.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>

#include <utility>

namespace CR {

Result<WorkspaceView> WorkspaceView::Parse(Span<const StringView> lines)
{
	WorkspaceView view;

	for (const StringView line : lines)
	{
		CR_TRY(view.AddLine(line));
	}

	return view;
}

Result<> WorkspaceView::AddLine(StringView line)
{
	const StringView trimmed = line.Trimmed();
	const bool is_exclude = trimmed.StartsWith("-");
	const StringView text = is_exclude ? trimmed.Substring(1) : trimmed;

	if (text.StartsWith("//"))
	{
		return CR_MAKE_ERROR("The view line '{}' names a depot path, and a view holds paths below the stream", line);
	}

	Result<PathPattern> pattern = PathPattern::Parse(text);

	if (!pattern)
	{
		return CR_MAKE_ERROR("The view line '{}' is refused: {}", line, pattern.error().Message());
	}

	mLines.PushBack(WorkspaceViewLine{std::move(*pattern), is_exclude});

	return {};
}

bool WorkspaceView::IncludesFolded(StringView folded_stream_path) const
{
	for (size_t index = mLines.Size(); index > 0; --index)
	{
		const WorkspaceViewLine& line = mLines[index - 1];

		if (line.Pattern.MatchesFolded(folded_stream_path))
		{
			return !line.bExclude;
		}
	}

	return false;
}

bool WorkspaceView::Includes(StringView stream_path) const
{
	const String folded = FoldPathCase(stream_path);

	return IncludesFolded(folded.View());
}

bool WorkspaceView::Includes(const DepotPath& path) const
{
	return IncludesFolded(path.FoldedStreamPath());
}

String WorkspaceView::FormatLine(size_t index) const
{
	const WorkspaceViewLine& line = mLines[index];
	String text;

	if (line.bExclude)
	{
		text.PushBack('-');
	}

	text.Append(line.Pattern.View());

	return text;
}

} // namespace CR

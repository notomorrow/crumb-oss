// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/FilelogApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/Reflection/Enum.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<uint32> gArgFilelogMax("FilelogApplet.Max", 0, "The most revisions to list, or 0 for all");
Arg<String> gArgFilelogUpTo("FilelogApplet.UpTo", "", "Lists revisions at or before this change, e.g. @120");
Arg<bool> gArgFilelogJson("FilelogApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> FilelogApplet::Run()
{
	const Array<String> paths = GetPositionalWords();

	if (paths.Size() != 1)
	{
		return CR_MAKE_ERROR("Usage: crumb filelog <file> [-Max N] [-UpTo @N] [-Json]");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	String stream_path;
	if (const Result<String> local_path = workspace.ResolveStreamPath(paths[0].View(), current.View()))
	{
		stream_path = *local_path;
	}
	else
	{
		stream_path = paths[0];
	}

	FileLogOptions options;
	options.StreamPath = stream_path;
	options.MaxRevisions = gArgFilelogMax.Get();

	if (!gArgFilelogUpTo.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.UpTo, ParseChangeNumber(gArgFilelogUpTo.Get().View()));
	}

	CR_TRY_ASSIGN(const Array<FileLogEntry> entries, FromClient(GetFileLog(workspace, connection, options)));

	Array<OutputLine> lines;
	lines.Reserve(entries.Size());

	for (const FileLogEntry& entry : entries)
	{
		const RevisionRecord& rev = entry.Revision;
		String detail = Format(
			"{} by {} ({}) '{}'",
			rev.Action,
			rev.UserName,
			FormatUtcTime(rev.Time),
			FirstLine(rev.Description.View()));

		if (!rev.SourcePath.IsEmpty())
		{
			detail.Append(Format(" from {}@{}", rev.SourcePath, static_cast<uint64>(rev.SourceChange)));
		}

		lines.PushBack(OutputLine{
			Format("@{}", static_cast<uint64>(rev.Change)),
			entry.StreamPath,
			std::move(detail)});
	}

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgFilelogJson.Get());
}

CR_DEFINE_APPLET(FilelogApplet)

} // namespace CR::Cli

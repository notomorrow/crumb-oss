// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/AnnotateApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgAnnotateJson("AnnotateApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> AnnotateApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.Size() != 1)
	{
		return CR_MAKE_ERROR("Usage: crumb annotate <file>[@change] [-Json]");
	}

	StringView path = words[0].View();
	ChangeId up_to = kHeadChange;

	if (const size_t at = path.FindLast('@'); at != kInvalidIndex)
	{
		CR_TRY_ASSIGN(up_to, ParseChangeNumber(path.Substring(at)));
		path = path.Substring(0, at);
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	CR_TRY_ASSIGN(
		const AnnotateResult result,
		FromClient(AnnotateFile(workspace, connection, path, current.View(), up_to)));

	if (result.bBinary)
	{
		return CR_MAKE_ERROR("{} is a binary file and cannot be annotated", result.StreamPath);
	}

	if (gArgAnnotateJson.Get())
	{
		Array<OutputLine> lines;
		lines.Reserve(result.Lines.Size());

		for (const AnnotatedLine& line : result.Lines)
		{
			lines.PushBack(OutputLine{
				Format("@{}", static_cast<uint64>(line.Change)),
				Format("{}:{}", line.LineNumber, line.UserName),
				line.Text});
		}

		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), true);
	}

	String output;
	for (const AnnotatedLine& line : result.Lines)
	{
		output.Append(Format("@{:>6} {:<12} {:>5} | {}\n", static_cast<uint64>(line.Change), line.UserName, line.LineNumber, line.Text));
	}

	return WriteOutput(output.View());
}

CR_DEFINE_APPLET(AnnotateApplet)

} // namespace CR::Cli

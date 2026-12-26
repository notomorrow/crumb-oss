// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/ResolveApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/ResolveFiles.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgResolveAuto("Resolve.Auto", false, "Merges text files and accepts results without conflicts, the default");
Arg<bool> gArgResolveTheirs("Resolve.Theirs", false, "Takes the synced revision whole");
Arg<bool> gArgResolveYours("Resolve.Yours", false, "Keeps the local file whole");
Arg<bool> gArgResolveMarkers("Resolve.Markers", false, "Writes the merge with conflict markers into the file and counts it resolved");
Arg<bool> gArgResolveTool("Resolve.Tool", false, "Runs the merge tool -MergeTool names and takes its output when it exits with 0");
Arg<String> gArgResolveMergeTool("Resolve.MergeTool", "", "The merge tool command for -Tool, with {Base}, {Theirs}, {Yours} and {Out} in it");

Result<EResolveMode> ChooseMode()
{
	EResolveMode mode = EResolveMode::Auto;
	uint32 count = 0;

	const struct
	{
		bool bSet;
		EResolveMode Mode;
	} flags[] = {
		{gArgResolveAuto.Get(), EResolveMode::Auto},
		{gArgResolveTheirs.Get(), EResolveMode::Theirs},
		{gArgResolveYours.Get(), EResolveMode::Yours},
		{gArgResolveMarkers.Get(), EResolveMode::Markers},
		{gArgResolveTool.Get(), EResolveMode::Tool},
	};

	for (const auto& flag : flags)
	{
		if (flag.bSet)
		{
			mode = flag.Mode;
			++count;
		}
	}

	if (count > 1)
	{
		return CR_MAKE_ERROR("Give at most one of -Auto, -Theirs, -Yours, -Markers and -Tool");
	}

	if (!gArgResolveMergeTool.Get().IsEmpty() && mode != EResolveMode::Tool)
	{
		return CR_MAKE_ERROR("-MergeTool can only be used with -Tool");
	}

	return mode;
}

} // namespace

Result<void> ResolveApplet::Run()
{
	CR_TRY_ASSIGN(const EResolveMode mode, ChooseMode());
	const Array<String> words = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	const String merge_tool = gArgResolveMergeTool.Get();
	ResolveOptions options;
	options.Paths = Span<const String>(words.Data(), words.Size());
	options.CurrentFolder = current.View();
	options.Mode = mode;
	options.MergeTool = merge_tool.View();
	options.pTasks = GetTaskSystem();
	CR_TRY_ASSIGN(const ResolveFilesResult result, FromClient(ResolveFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeResolveResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	size_t unresolved = 0;

	for (const ResolvedFile& file : result.Files)
	{
		unresolved += file.Outcome == EResolveOutcome::Resolved ? 0 : 1;
	}

	if (unresolved > 0)
	{
		return CR_MAKE_ERROR("{} file(s) still need attention", unresolved);
	}

	return {};
}

CR_DEFINE_APPLET(ResolveApplet)

} // namespace CR::Cli

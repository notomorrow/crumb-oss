// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/VerifyApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/VerifyWorkspace.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgVerifyJson("VerifyApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> VerifyApplet::Run()
{
	const Array<String> paths = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	CR_TRY_ASSIGN(
		const VerifyWorkspaceResult result,
		FromClient(VerifyWorkspace(workspace, Span<const String>(paths.Data(), paths.Size()), current.View(), GetTaskSystem())));

	Array<OutputLine> lines;
	lines.Reserve(result.Issues.Size() + 1);

	for (const VerifyIssue& issue : result.Issues)
	{
		lines.PushBack(OutputLine{issue.Issue, issue.StreamPath, issue.Detail});
	}

	if (result.Issues.IsEmpty())
	{
		lines.PushBack(OutputLine{
			String("ok"),
			workspace.GetConfig().Name,
			Format("{} file(s) verified clean", result.Checked)});
	}

	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgVerifyJson.Get()));

	if (!result.Issues.IsEmpty())
	{
		return CR_MAKE_ERROR("{} integrity issue(s) found across {} file(s)", result.Issues.Size(), result.Checked);
	}

	return {};
}

CR_DEFINE_APPLET(VerifyApplet)

} // namespace CR::Cli

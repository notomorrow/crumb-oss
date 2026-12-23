// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/DeleteApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/DeleteFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgDeleteChange("Delete.Change", "default", "The pending change to open the deletes in, p31 or default");

} // namespace

Result<void> DeleteApplet::Run()
{
	const Array<String> paths = GetPositionalWords();

	if (paths.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb delete <files> [-Change p31]");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	DeleteOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(gArgDeleteChange.Get().View()));

	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(const OpeningResult result, FromClient(DeleteFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeOpeningResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	if (result.Opened.IsEmpty())
	{
		return CR_MAKE_ERROR("No file was opened for delete");
	}

	return {};
}

CR_DEFINE_APPLET(DeleteApplet)

} // namespace CR::Cli

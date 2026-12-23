// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/UnshelveApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Shelves.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgUnshelveInto("UnshelveApplet.Into", "default", "Pending change to open the unshelved files in, p40 or default");
Arg<bool> gArgUnshelveForce("UnshelveApplet.Force", false, "Overrides newer exclusive revisions and already-opened files");

} // namespace

Result<void> UnshelveApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb unshelve <p31> [files] [-Into p40] [-Force]");
	}

	CR_TRY_ASSIGN(const PendingChangeId shelf_change, ParsePendingChangeId(words[0].View()));

	if (shelf_change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("Unshelve needs a numbered pending change such as p31");
	}

	CR_TRY_ASSIGN(const PendingChangeId target_change, ParsePendingChangeId(gArgUnshelveInto.Get().View()));
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	Array<String> paths;

	for (size_t index = 1; index < words.Size(); ++index)
	{
		paths.PushBack(words[index]);
	}

	UnshelveOptions options;
	options.ShelfChange = shelf_change;
	options.TargetChange = target_change;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.bForce = gArgUnshelveForce.Get();
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();

	CR_TRY_ASSIGN(const UnshelveResult result, FromClient(UnshelveFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeUnshelveResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	size_t refused = 0;

	for (const UnshelveFileResult& file : result.Files)
	{
		if (file.Outcome == EUnshelveOutcome::Refused)
		{
			++refused;
		}
	}

	if (refused == result.Files.Size())
	{
		return CR_MAKE_ERROR("No file was unshelved from {}", FormatPendingChangeId(shelf_change));
	}

	return {};
}

CR_DEFINE_APPLET(UnshelveApplet)

} // namespace CR::Cli

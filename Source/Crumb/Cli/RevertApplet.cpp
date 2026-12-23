// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/RevertApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgRevertUnchanged("Revert.Unchanged", false, "Reverts only files opened for edit that equal their have revision");
Arg<String> gArgRevertChange("Revert.Change", "", "Reverts only files in this pending change, p31 or default");
Arg<bool> gArgRevertKeep("Revert.Keep", false, "Keeps local edits on disk while clearing the opened state");
Arg<bool> gArgRevertDeleteAdded("Revert.DeleteAdded", false, "Deletes files opened for add from disk as well");

} // namespace

Result<void> RevertApplet::Run()
{
	const Array<String> paths = GetPositionalWords();

	if (paths.IsEmpty() && !gArgRevertUnchanged.Get() && gArgRevertChange.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb revert <files> [-Unchanged] [-Change p31|default] [-Keep] [-DeleteAdded]");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	RevertOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.bOnlyUnchanged = gArgRevertUnchanged.Get();
	options.bKeepLocal = gArgRevertKeep.Get();
	options.bDeleteAdded = gArgRevertDeleteAdded.Get();
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();

	if (!gArgRevertChange.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(gArgRevertChange.Get().View()));
	}

	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(const RevertFilesResult result, FromClient(RevertFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeRevertFilesResult(result);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()));
}

CR_DEFINE_APPLET(RevertApplet)

} // namespace CR::Cli

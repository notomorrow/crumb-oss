// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/SyncApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/SyncFiles.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgSyncForce("SyncApplet.Force", false, "Replaces files changed without checkout and untracked files in the way");
Arg<bool> gArgSyncKeep("SyncApplet.Keep", false, "Updates workspace have state without modifying local files on disk (flush)");
Arg<bool> gArgSyncAllowMassDelete("SyncApplet.AllowMassDelete", false, "Deletes files even when the sync would delete a quarter or more of the workspace");
Arg<bool> gArgSyncPreview("SyncApplet.Preview", false, "Shows what would change and changes nothing");
Arg<bool> gArgSyncJson("SyncApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> SyncApplet::Run()
{
	const Array<String> words = GetPositionalWords();
	CR_TRY_ASSIGN(const SyncArguments arguments, ParseSyncArguments(Span<const String>(words.Data(), words.Size())));
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	SyncOptions options;
	options.Paths = Span<const String>(arguments.Paths.Data(), arguments.Paths.Size());
	options.CurrentFolder = current.View();
	options.Target = arguments.Target;
	options.TargetRevision = arguments.TargetRevision;
	options.bNone = arguments.bNone;
	options.bForce = gArgSyncForce.Get();
	options.bKeepLocal = gArgSyncKeep.Get();
	options.bAllowMassDelete = gArgSyncAllowMassDelete.Get();
	options.bPreview = gArgSyncPreview.Get();
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();
	CR_TRY_ASSIGN(const SyncFilesResult result, FromClient(SyncFiles(workspace, connection, nullptr, options)));
	const Array<OutputLine> lines = DescribeSyncResult(result);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgSyncJson.Get());
}

CR_DEFINE_APPLET(SyncApplet)

} // namespace CR::Cli

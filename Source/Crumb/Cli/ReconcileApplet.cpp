// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/ReconcileApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/ReconcileFiles.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgReconcilePreview("Reconcile.Preview", false, "Shows what would be opened and opens nothing");
Arg<String> gArgReconcileChange("Reconcile.Change", "default", "The pending change to open the files in, p31 or default");
Arg<bool> gArgReconcileJson("Reconcile.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> ReconcileApplet::Run()
{
	const Array<String> paths = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	ReconcileOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.bPreview = gArgReconcilePreview.Get();
	options.pTasks = GetTaskSystem();
	CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(gArgReconcileChange.Get().View()));
	CR_TRY_ASSIGN(const ReconcileResult result, FromClient(ReconcileFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeReconcileResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgReconcileJson.Get()));

	if (!result.Refused.IsEmpty())
	{
		return CR_MAKE_ERROR("{} file(s) could not be reconciled", result.Refused.Size());
	}

	return {};
}

CR_DEFINE_APPLET(ReconcileApplet)

} // namespace CR::Cli

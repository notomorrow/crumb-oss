// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/CheckoutApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/CheckoutFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgCheckoutChange("Checkout.Change", "default", "The pending change to open the files in, p31 or default");
Arg<bool> gArgCheckoutSync("Checkout.Sync", false, "Syncs exclusive files that are behind head before opening them");

} // namespace

Result<void> RunCheckoutCommand(StringView change_text, bool sync_first, TaskSystem* tasks, StringView command_name)
{
	const Array<String> paths = GetPositionalWords();

	if (paths.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb {} <files> [-Change p31] [-Sync]", command_name);
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	CheckoutOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(change_text));
	options.bSyncFirst = sync_first;
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = tasks;

	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(const CheckoutResult result, FromClient(CheckoutFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeCheckoutResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	if (result.Opened.IsEmpty())
	{
		return CR_MAKE_ERROR("No file was opened for edit");
	}

	return {};
}

Result<void> CheckoutApplet::Run()
{
	return RunCheckoutCommand(gArgCheckoutChange.Get().View(), gArgCheckoutSync.Get(), GetTaskSystem());
}

CR_DEFINE_APPLET(CheckoutApplet)

} // namespace CR::Cli

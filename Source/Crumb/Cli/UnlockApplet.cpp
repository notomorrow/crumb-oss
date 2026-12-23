// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/UnlockApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/FileLocks.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgUnlockForce("Unlock.Force", false, "Also breaks other workspaces' locks, reverting their opens of the files");

} // namespace

Result<void> UnlockApplet::Run()
{
	const Array<String> paths = GetPositionalWords();

	if (paths.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb unlock <files> [-Force]");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(
		const UnlockFilesResult result,
		FromClient(UnlockFiles(workspace, connection, Span<const String>(paths.Data(), paths.Size()), current.View(), gArgUnlockForce.Get())));
	const Array<OutputLine> lines = DescribeUnlockResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	if (result.Unlocked.IsEmpty() && result.Broken.IsEmpty())
	{
		return CR_MAKE_ERROR("No lock was released");
	}

	return {};
}

CR_DEFINE_APPLET(UnlockApplet)

} // namespace CR::Cli

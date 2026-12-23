// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/LockApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/FileLocks.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

} // namespace

Result<void> LockApplet::Run()
{
	const Array<String> paths = GetPositionalWords();

	if (paths.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb lock <files>");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(
		const LockFilesResult result,
		FromClient(LockFiles(workspace, connection, Span<const String>(paths.Data(), paths.Size()), current.View())));
	const Array<OutputLine> lines = DescribeLockResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	if (result.Locked.IsEmpty())
	{
		return CR_MAKE_ERROR("No file was locked; lock takes files this workspace has opened");
	}

	return {};
}

CR_DEFINE_APPLET(LockApplet)

} // namespace CR::Cli

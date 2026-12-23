// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/StatusApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/GetStatus.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgStatusVerify("StatusApplet.Verify", false, "Hashes every file rather than trusting sizes and write times");
Arg<bool> gArgStatusOffline("StatusApplet.Offline", false, "Uses the local copy of the opened files without asking the server");
Arg<bool> gArgStatusJson("StatusApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> StatusApplet::Run()
{
	const Array<String> paths = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	Optional<Connection> connection;

	if (!gArgStatusOffline.Get())
	{
		ClientResult<Connection> connected = ConnectWorkspace(workspace);

		if (connected)
		{
			connection = std::move(*connected);
		}
		else
		{
			const String warning = Format(
				"warning: couldn't reach the server, using the local copy of opened files ({})\n",
				ToCommandError(connected.error()).Message());
			(void)File::StandardError().Write(warning.View());
		}
	}

	StatusOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.bVerify = gArgStatusVerify.Get();
	options.pTasks = GetTaskSystem();
	CR_TRY_ASSIGN(const WorkspaceScan scan, FromClient(GetStatus(workspace, connection.HasValue() ? &*connection : nullptr, options)));
	const Array<OutputLine> lines = DescribeWorkspaceStatus(scan);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgStatusJson.Get());
}

CR_DEFINE_APPLET(StatusApplet)

} // namespace CR::Cli

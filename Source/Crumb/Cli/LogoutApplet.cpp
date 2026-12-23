// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/LogoutApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/LogoutServer.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgLogoutServer("Logout.Server", "", "The server, host:port, or the current workspace's when empty");

} // namespace

Result<void> LogoutApplet::Run()
{
	if (!GetPositionalWords().IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb logout [-Server host:port]");
	}

	String server = gArgLogoutServer.Get();

	if (server.IsEmpty())
	{
		Result<Workspace> workspace = FindCurrentWorkspace();

		if (!workspace)
		{
			return CR_MAKE_ERROR("Usage: crumb logout -Server host:port, or run it in a workspace");
		}

		server = workspace->GetConfig().Server;
	}

	CR_TRY_ASSIGN(const LogoutResult result, FromClient(LogoutFromServer(server.View())));
	String detail = result.bHadToken ? String("dropped the stored token") : String("no token was stored");

	if (result.bRevoked)
	{
		detail.Append(", revoked on the server");
	}
	else if (!result.bReachedServer && result.bHadToken)
	{
		detail.Append(", the server couldn't be told");
	}

	const OutputLine line{String("logged-out"), server, detail};

	return WriteOutputLines(Span<const OutputLine>(&line, 1));
}

CR_DEFINE_APPLET(LogoutApplet)

} // namespace CR::Cli

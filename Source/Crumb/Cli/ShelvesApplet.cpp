// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/ShelvesApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Time.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Shelves.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgShelvesUser("ShelvesApplet.User", "", "Filter shelves by owner user name");
Arg<String> gArgShelvesStream("ShelvesApplet.Stream", "", "Filter shelves by stream root, such as //Game/Main");
Arg<String> gArgShelvesServer("ShelvesApplet.Server", "", "Server address (host:port) when listing outside a workspace");
Arg<bool> gArgShelvesJson("ShelvesApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> ShelvesApplet::Run()
{
	if (!GetPositionalWords().IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb shelves [-User <name>] [-Stream <path>] [-Server <host:port>] [-Json]");
	}

	Connection connection;
	const String server = gArgShelvesServer.Get();

	if (!server.IsEmpty())
	{
		CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(server.View())));
		CR_TRY_ASSIGN(connection, FromClient(Connection::Open(server.View(), token.View())));
	}
	else
	{
		CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
		CR_TRY_ASSIGN(connection, FromClient(ConnectWorkspace(workspace)));
	}

	ListShelvesOptions options;
	options.UserName = gArgShelvesUser.Get();
	options.Stream = gArgShelvesStream.Get();

	CR_TRY_ASSIGN(const Array<ShelfRecord> shelves, FromClient(ListShelves(connection, options)));
	const uint64 now_seconds = NowMilliseconds() / 1000;
	const Array<OutputLine> lines = DescribeShelves(Span<const ShelfRecord>(shelves.Data(), shelves.Size()), now_seconds);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgShelvesJson.Get());
}

CR_DEFINE_APPLET(ShelvesApplet)

} // namespace CR::Cli

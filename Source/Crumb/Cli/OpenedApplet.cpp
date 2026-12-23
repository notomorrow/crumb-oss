// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/OpenedApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/ListOpened.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgOpenedAll("Opened.All", false, "Lists every workspace's opened files in the stream");
Arg<bool> gArgOpenedJson("Opened.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> OpenedApplet::Run()
{
	const Array<String> paths = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	ListOpenedOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.bAllWorkspaces = gArgOpenedAll.Get();
	CR_TRY_ASSIGN(const Array<OpenedRecord> records, FromClient(ListOpenedFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeOpenedList(Span<const OpenedRecord>(records.Data(), records.Size()), options.bAllWorkspaces);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgOpenedJson.Get());
}

CR_DEFINE_APPLET(OpenedApplet)

} // namespace CR::Cli

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/LogApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<uint32> gArgLogMax("LogApplet.Max", 0, "The most changes to list, or 0 for all");
Arg<String> gArgLogUpTo("LogApplet.UpTo", "", "Lists changes at or before this change number, e.g. @120");
Arg<String> gArgLogUser("LogApplet.User", "", "Lists only changes submitted by this user");
Arg<String> gArgLogWorkspace("LogApplet.Workspace", "", "Lists only changes submitted from this workspace");
Arg<String> gArgLogFilter("LogApplet.Filter", "", "Lists only changes whose description contains this text");
Arg<bool> gArgLogJson("LogApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> LogApplet::Run()
{
	const Array<String> paths = GetPositionalWords();
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	LogOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.MaxChanges = gArgLogMax.Get();
	options.UserName = gArgLogUser.Get();
	options.WorkspaceName = gArgLogWorkspace.Get();
	options.DescriptionFilter = gArgLogFilter.Get();

	if (!gArgLogUpTo.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.UpTo, ParseChangeNumber(gArgLogUpTo.Get().View()));
	}

	CR_TRY_ASSIGN(const Array<ChangeRecord> changes, FromClient(GetLog(workspace, connection, options)));

	const Array<OutputLine> lines = DescribeLog(Span<const ChangeRecord>(changes.Data(), changes.Size()));

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgLogJson.Get());
}

CR_DEFINE_APPLET(LogApplet)

} // namespace CR::Cli

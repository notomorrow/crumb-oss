// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/AddApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/AddFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgAddType("AddApplet.Type", "", "The type to open every file with, such as Text or Binary+Executable");
Arg<String> gArgAddChange("AddApplet.Change", "", "The pending change to add the files into, p31 or default");

} // namespace

Result<void> AddApplet::Run()
{
	const Array<String> paths = GetPositionalWords();

	if (paths.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb add <files> [-Type <type>] [-Change p31|default]");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	AddFilesOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.pTasks = GetTaskSystem();

	if (!gArgAddType.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Type, FileType::Parse(gArgAddType.Get().View()));
	}

	if (!gArgAddChange.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(gArgAddChange.Get().View()));
	}

	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(const AddFilesResult result, FromClient(AddFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeAddResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	if (result.Added.IsEmpty())
	{
		return CR_MAKE_ERROR("No file was opened for add");
	}

	return {};
}

CR_DEFINE_APPLET(AddApplet)

} // namespace CR::Cli

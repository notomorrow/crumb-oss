// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/UndoApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgUndoChange("UndoApplet.Change", "", "The pending change to place rolled-back files into, p31 or default");
Arg<bool> gArgUndoJson("UndoApplet.Json", false, "Prints one JSON object per line");

} // namespace

Result<void> UndoApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb undo <@change> [paths] [-Change p31|default] [-Json]");
	}

	CR_TRY_ASSIGN(const ChangeId change, ParseChangeNumber(words[0].View()));
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	Array<String> paths;
	for (size_t index = 1; index < words.Size(); ++index)
	{
		paths.PushBack(words[index]);
	}

	UndoOptions options;
	options.Change = change;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();

	if (!gArgUndoChange.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.TargetChange, ParsePendingChangeId(gArgUndoChange.Get().View()));
	}

	CR_TRY_ASSIGN(const UndoResult result, FromClient(UndoChange(workspace, connection, options)));

	Array<OutputLine> lines;
	lines.Reserve(result.Files.Size());

	for (const UndoFileResult& file : result.Files)
	{
		lines.PushBack(OutputLine{file.Action, file.StreamPath, file.Detail});
	}

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgUndoJson.Get());
}

CR_DEFINE_APPLET(UndoApplet)

} // namespace CR::Cli

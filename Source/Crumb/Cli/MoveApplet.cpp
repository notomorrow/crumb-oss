// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/MoveApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/MoveFiles.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgMoveChange("Move.Change", "default", "The pending change to open the move in, p31 or default");
Arg<String> gArgMoveType("Move.Type", "", "The type to submit the moved files with, where otherwise they keep theirs");
Arg<bool> gArgMoveKeep("Move.Keep", false, "Records a move already made on disk, leaving the files where they are");

} // namespace

Result<void> MoveApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.Size() != 2)
	{
		return CR_MAKE_ERROR("Usage: crumb move <from> <to>, where a folder is written folder/...");
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	MoveOptions options;
	options.Source = words[0].View();
	options.Target = words[1].View();
	options.CurrentFolder = current.View();

	CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(gArgMoveChange.Get().View()));

	options.bKeepLocal = gArgMoveKeep.Get();

	if (!gArgMoveType.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Type, FileType::Parse(gArgMoveType.Get().View()));
	}

	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(const MoveResult result, FromClient(MoveFiles(workspace, connection, options)));

	const Array<OutputLine> lines = DescribeMoveResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size())));

	if (result.Moved.IsEmpty())
	{
		return CR_MAKE_ERROR("Nothing was moved");
	}

	return {};
}

CR_DEFINE_APPLET(MoveApplet)

} // namespace CR::Cli

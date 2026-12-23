// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/ShelveApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/RevertFiles.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Shelves.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgShelveChange("ShelveApplet.Change", "default", "Pending change to shelve or delete, p31 or default");
Arg<bool> gArgShelveRevert("ShelveApplet.Revert", false, "Reverts the shelved files locally after storing them");
Arg<bool> gArgShelveDelete("ShelveApplet.Delete", false, "Deletes a shelf or matching files from it");
Arg<String> gArgShelveDescription("ShelveApplet.Description", "", "Description when moving files from default into a new pending change");

} // namespace

Result<void> ShelveApplet::Run()
{
	const Array<String> words = GetPositionalWords();
	const bool deleting = gArgShelveDelete.Get();
	const bool reverting = gArgShelveRevert.Get();

	if (deleting && reverting)
	{
		return CR_MAKE_ERROR("-Delete and -Revert can't be used together");
	}

	CR_TRY_ASSIGN(PendingChangeId change, ParsePendingChangeId(gArgShelveChange.Get().View()));
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	if (deleting)
	{
		Array<String> file_words;

		if (change == kDefaultPendingChange)
		{
			if (words.IsEmpty())
			{
				return CR_MAKE_ERROR("Usage: crumb shelve -Delete <p31> [files]");
			}

			CR_TRY_ASSIGN(change, ParsePendingChangeId(words[0].View()));

			if (change == kDefaultPendingChange)
			{
				return CR_MAKE_ERROR("The default pending change has no shelf; name a numbered change such as p31");
			}

			for (size_t index = 1; index < words.Size(); ++index)
			{
				file_words.PushBack(words[index]);
			}
		}
		else
		{
			file_words = words;
		}

		Array<String> patterns;

		if (!file_words.IsEmpty())
		{
			CR_TRY_ASSIGN(
				patterns,
				FromClient(ResolvePathPatterns(workspace, Span<const String>(file_words.Data(), file_words.Size()), current.View())));
		}

		CR_TRY_ASSIGN(
			const DeleteShelfResult deleted,
			FromClient(DeleteShelf(connection, change, Span<const String>(patterns.Data(), patterns.Size()))));
		const Array<OutputLine> lines = DescribeDeleteShelfResult(change, deleted);

		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()));
	}

	ShelveOptions options;
	options.Paths = Span<const String>(words.Data(), words.Size());
	options.CurrentFolder = current.View();
	options.Change = change;
	options.Description = gArgShelveDescription.Get();
	options.bRevert = reverting;
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();

	CR_TRY_ASSIGN(const ShelveResult result, FromClient(ShelveFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeShelveResult(result);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()));
}

CR_DEFINE_APPLET(ShelveApplet)

} // namespace CR::Cli

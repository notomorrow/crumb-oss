// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/ChangeApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/ListOpened.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgChangeDescription("Change.Description", "", "The pending change's description");
Arg<String> gArgChangeTo("Change.To", "", "For change move, the pending change to move the files to, p31 or default");
Arg<String> gArgChangeType("Change.Type", "", "For change move, a new type for the files");
Arg<bool> gArgChangeAll("Change.All", false, "For change list, every workspace's pending changes in the stream");
Arg<bool> gArgChangeJson("Change.Json", false, "Prints one JSON object per line");

constexpr StringView kChangeUsage = "Usage: crumb change new -Description \"...\" | list | edit p31|@42 -Description \"...\" | delete p31 | move <files> -To p31";

Result<void> ListChanges(Workspace& workspace, Connection& connection)
{
	CR_TRY_ASSIGN(const Array<PendingChangeRecord> changes, FromClient(ListPendingChanges(connection, gArgChangeAll.Get())));
	CR_TRY(FromClient(RefreshOpenedCopy(workspace, connection)));
	CR_TRY_ASSIGN(const Array<OpenedRow> opened, workspace.GetHaveList().GetOpened());
	uint32 default_count = 0;

	for (const OpenedRow& row : opened)
	{
		default_count += row.PendingChange == kDefaultPendingChange ? 1 : 0;
	}

	const Array<OutputLine> lines = DescribePendingChanges(Span<const PendingChangeRecord>(changes.Data(), changes.Size()), default_count);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgChangeJson.Get());
}

Result<PendingChangeId> ParseNumberedChange(const Array<String>& words)
{
	if (words.Size() != 2)
	{
		return CR_MAKE_ERROR(kChangeUsage);
	}

	CR_TRY_ASSIGN(const PendingChangeId change, ParsePendingChangeId(words[1].View()));

	if (change == kDefaultPendingChange)
	{
		return CR_MAKE_ERROR("The default change has no description and can't be deleted");
	}

	return change;
}

Result<void> WriteChangeLine(StringView state, const PendingChangeRecord& change)
{
	const OutputLine line{String(state), FormatPendingChangeId(change.Change), Format("'{}'", FirstLine(change.Description.View()))};

	return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgChangeJson.Get());
}

} // namespace

Result<void> ChangeApplet::Run()
{
	Array<String> words = GetPositionalWords();

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR(kChangeUsage);
	}

	const String verb = words[0];
	const bool is_new = EqualsIgnoreAsciiCase(verb.View(), "new");
	const bool is_list = EqualsIgnoreAsciiCase(verb.View(), "list");
	const bool is_edit = EqualsIgnoreAsciiCase(verb.View(), "edit");
	const bool is_delete = EqualsIgnoreAsciiCase(verb.View(), "delete");
	const bool is_move = EqualsIgnoreAsciiCase(verb.View(), "move");

	if (!is_new && !is_list && !is_edit && !is_delete && !is_move)
	{
		return CR_MAKE_ERROR(kChangeUsage);
	}

	if ((is_new || is_list) && words.Size() != 1)
	{
		return CR_MAKE_ERROR(kChangeUsage);
	}

	PendingChangeId edit_or_delete_id = kDefaultPendingChange;
	Optional<ChangeId> edit_submitted_id;

	if (is_edit)
	{
		if (words.Size() != 2)
		{
			return CR_MAKE_ERROR(kChangeUsage);
		}

		if (!gArgChangeDescription.IsSet())
		{
			return CR_MAKE_ERROR("crumb change edit requires -Description \"...\"");
		}

		if (const Result<ChangeId> submitted = ParseChangeNumber(words[1].View()))
		{
			edit_submitted_id = *submitted;
		}
		else
		{
			CR_TRY_ASSIGN(edit_or_delete_id, ParseNumberedChange(words));
		}
	}
	else if (is_delete)
	{
		CR_TRY_ASSIGN(edit_or_delete_id, ParseNumberedChange(words));
	}
	else if (is_move)
	{
		if (words.Size() < 2 || (gArgChangeTo.Get().IsEmpty() && gArgChangeType.Get().IsEmpty()))
		{
			return CR_MAKE_ERROR(kChangeUsage);
		}
	}

	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	if (is_new)
	{
		CR_TRY_ASSIGN(const PendingChangeRecord change, FromClient(CreatePendingChange(connection, gArgChangeDescription.Get().View())));

		return WriteChangeLine("created", change);
	}

	if (is_list)
	{
		return ListChanges(workspace, connection);
	}

	if (is_edit)
	{
		if (edit_submitted_id.HasValue())
		{
			CR_TRY_ASSIGN(
				const ChangeRecord updated,
				FromClient(UpdateChangeDescription(connection, *edit_submitted_id, gArgChangeDescription.Get().View())));
			const OutputLine line{
				String("updated"),
				Format("@{}", static_cast<uint64>(updated.Change)),
				Format("'{}'", FirstLine(updated.Description.View()))};
			return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgChangeJson.Get());
		}

		CR_TRY_ASSIGN(const PendingChangeRecord change, FromClient(UpdatePendingChange(connection, edit_or_delete_id, gArgChangeDescription.Get().View())));

		return WriteChangeLine("updated", change);
	}

	if (is_delete)
	{
		CR_TRY_ASSIGN(const bool deleted, FromClient(DeletePendingChange(connection, edit_or_delete_id)));
		const OutputLine line{String(deleted ? "deleted" : "absent"), FormatPendingChangeId(edit_or_delete_id), String(deleted ? "" : "already gone")};

		return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgChangeJson.Get());
	}

	Array<String> paths;

	for (size_t index = 1; index < words.Size(); ++index)
	{
		paths.PushBack(words[index]);
	}

	ReopenOptions options;
	options.Paths = Span<const String>(paths.Data(), paths.Size());
	options.CurrentFolder = current.View();

	if (!gArgChangeTo.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Change, ParsePendingChangeId(gArgChangeTo.Get().View()));
	}

	if (!gArgChangeType.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(options.Type, FileType::Parse(gArgChangeType.Get().View()));
	}

	CR_TRY_ASSIGN(const OpeningResult result, FromClient(ReopenFiles(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeOpeningResult(result);
	CR_TRY(WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgChangeJson.Get()));

	if (!result.Refused.IsEmpty())
	{
		return CR_MAKE_ERROR("{} file(s) could not be reopened", result.Refused.Size());
	}

	if (result.Opened.IsEmpty())
	{
		return CR_MAKE_ERROR("No opened file matched");
	}

	return {};
}

CR_DEFINE_APPLET(ChangeApplet)

} // namespace CR::Cli

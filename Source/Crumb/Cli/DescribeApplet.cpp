// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/DescribeApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/TextParsing.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/ListOpened.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Shelves.hpp>

namespace CR::Cli {

namespace {

Arg<bool> gArgDescribeJson("DescribeApplet.Json", false, "Prints one JSON object per line");

bool LooksLikePendingChange(StringView text)
{
	const StringView trimmed = text.Trimmed();

	return EqualsIgnoreAsciiCase(trimmed, "default") ||
	       (!trimmed.IsEmpty() && (trimmed[0] == kPendingChangePrefix || trimmed[0] == 'P'));
}

void AppendDescriptionLines(Array<OutputLine>& lines, StringView change_text, StringView description)
{
	StringView remaining = description.Trimmed();

	if (remaining.IsEmpty())
	{
		lines.PushBack(OutputLine{String("description"), String(change_text), String()});

		return;
	}

	while (true)
	{
		const size_t newline = remaining.Find('\n');
		StringView part = newline == kInvalidIndex ? remaining : remaining.Substring(0, newline);

		if (part.EndsWith("\r"))
		{
			part = part.Substring(0, part.Size() - 1);
		}

		lines.PushBack(OutputLine{String("description"), String(change_text), String(part)});

		if (newline == kInvalidIndex)
		{
			break;
		}

		remaining = remaining.Substring(newline + 1);
	}
}

} // namespace

Result<void> DescribeApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.Size() != 1)
	{
		return CR_MAKE_ERROR("Usage: crumb describe <change|p31|default>");
	}

	if (LooksLikePendingChange(words[0].View()))
	{
		CR_TRY_ASSIGN(const PendingChangeId pending_id, ParsePendingChangeId(words[0].View()));
		CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
		CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

		const String change_text = FormatPendingChangeId(pending_id);
		Array<OutputLine> lines;

		if (pending_id == kDefaultPendingChange)
		{
			lines.PushBack(OutputLine{String("pending"), change_text, Format("default change in {}", workspace.GetConfig().Stream)});
		}
		else
		{
			CR_TRY_ASSIGN(const Array<PendingChangeRecord> pending, FromClient(ListPendingChanges(connection, false)));
			const PendingChangeRecord* found = nullptr;

			for (const PendingChangeRecord& record : pending)
			{
				if (record.Change == pending_id)
				{
					found = &record;
					break;
				}
			}

			if (found == nullptr)
			{
				ClientResult<ShelfDescription> shelf = DescribeShelf(connection, pending_id);

				if (shelf.has_value())
				{
					const Array<OutputLine> shelf_lines = DescribeShelfLines(*shelf);

					return WriteOutputLines(Span<const OutputLine>(shelf_lines.Data(), shelf_lines.Size()), gArgDescribeJson.Get());
				}

				if (shelf.error().Code() != EErrorCode::NotFound)
				{
					return ToCommandError(shelf.error());
				}

				return CR_MAKE_ERROR("Pending change or shelf {} was not found", change_text);
			}

			lines.PushBack(OutputLine{String("pending"), change_text, Format("created {} by {}@{} in {}", FormatUtcTime(found->CreateTime), found->UserName, found->WorkspaceName, workspace.GetConfig().Stream)});
			AppendDescriptionLines(lines, change_text.View(), found->Description.View());
		}

		ListOpenedOptions opened_options;
		opened_options.Change = pending_id;
		CR_TRY_ASSIGN(const Array<OpenedRecord> opened, FromClient(ListOpenedFiles(workspace, connection, opened_options)));
		const Array<OutputLine> opened_lines = DescribeOpenedList(Span<const OpenedRecord>(opened.Data(), opened.Size()), false);

		for (const OutputLine& line : opened_lines)
		{
			lines.PushBack(line);
		}

		if (pending_id != kDefaultPendingChange)
		{
			ClientResult<ShelfDescription> shelf = DescribeShelf(connection, pending_id);

			if (shelf.has_value())
			{
				const Array<OutputLine> shelf_lines = DescribeShelfLines(*shelf);

				for (const OutputLine& line : shelf_lines)
				{
					if (line.State != "description")
					{
						lines.PushBack(line);
					}
				}
			}
			else if (shelf.error().Code() != EErrorCode::NotFound)
			{
				return ToCommandError(shelf.error());
			}
		}

		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgDescribeJson.Get());
	}

	CR_TRY_ASSIGN(const ChangeId change, ParseChangeNumber(words[0].View()));
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
	CR_TRY_ASSIGN(const ChangeDescription description, FromClient(DescribeChange(connection, change)));
	const Array<OutputLine> lines = DescribeChangeLines(description);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgDescribeJson.Get());
}

CR_DEFINE_APPLET(DescribeApplet)

} // namespace CR::Cli

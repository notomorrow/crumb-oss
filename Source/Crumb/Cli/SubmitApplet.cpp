// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/SubmitApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/PendingChanges.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Shelves.hpp>
#include <Crumb/Client/SubmitChange.hpp>

namespace CR::Cli {

namespace {

Arg<String> gArgSubmitDescription("SubmitApplet.Description", "", "Description of the change; a numbered pending change gives its own when empty");
Arg<String> gArgSubmitChange("SubmitApplet.Change", "default", "Pending change to submit, p31, or default");
Arg<String> gArgSubmitShelf("SubmitApplet.Shelf", "", "Numbered pending change whose shelf to submit straight from the server, such as p31");
Arg<String> gArgSubmitServer("SubmitApplet.Server", "", "Server address (host:port) when submitting a shelf outside a workspace");
Arg<bool> gArgSubmitKeepUnchanged("SubmitApplet.KeepUnchanged", false, "Submits files opened for edit that equal their base too, rather than reverting them");

} // namespace

Result<void> SubmitApplet::Run()
{
	if (!GetPositionalWords().IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: crumb submit [-Change p31|default] [-Description \"...\"] [-KeepUnchanged] [-Shelf p31]");
	}

	const String shelf_text = gArgSubmitShelf.Get();

	if (!shelf_text.IsEmpty())
	{
		if (gArgSubmitKeepUnchanged.Get())
		{
			return CR_MAKE_ERROR("-Shelf and -KeepUnchanged can't be used together");
		}

		CR_TRY_ASSIGN(const PendingChangeId change_flag, ParsePendingChangeId(gArgSubmitChange.Get().View()));

		if (change_flag != kDefaultPendingChange)
		{
			return CR_MAKE_ERROR("-Shelf and -Change can't be used together");
		}

		CR_TRY_ASSIGN(const PendingChangeId shelf_change, ParsePendingChangeId(shelf_text.View()));

		if (shelf_change == kDefaultPendingChange)
		{
			return CR_MAKE_ERROR("-Shelf needs a numbered pending change such as p31");
		}

		Connection connection;
		const String server = gArgSubmitServer.Get();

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

		SubmitShelfOptions shelf_options;
		shelf_options.Change = shelf_change;
		shelf_options.Description = gArgSubmitDescription.Get();
		CR_TRY_ASSIGN(const SubmitShelfClientResult result, FromClient(SubmitShelf(connection, shelf_options)));
		const Array<OutputLine> lines = DescribeSubmitShelfResult(result);

		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()));
	}

	CR_TRY_ASSIGN(const PendingChangeId change, ParsePendingChangeId(gArgSubmitChange.Get().View()));
	CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
	CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

	SubmitOptions options;
	options.Description = gArgSubmitDescription.Get();
	options.Change = change;
	options.bKeepUnchanged = gArgSubmitKeepUnchanged.Get();
	options.Transfer = MakeTransferOptions(workspace);
	options.Transfer.pTasks = GetTaskSystem();
	options.OnStage = [](ESubmitStage stage, const SubmitChangeResult& progress) -> ClientResult<> {
		String line;

		switch (stage)
		{
		case ESubmitStage::Chunked:
			line = Format("chunked {} file(s), key {}{}\n", progress.Files.Size(), progress.SubmitKey, progress.bResumed ? ", resuming" : "");
			break;
		case ESubmitStage::Begun:
			line = Format("begun: {} chunk(s) missing on the server\n", progress.MissingChunks);
			break;
		case ESubmitStage::Uploaded:
			line = Format("uploaded: {} chunk(s), {} raw, committing\n", progress.Upload.ChunksSent, FormatByteSize(progress.Upload.RawBytes));
			break;
		case ESubmitStage::Committed:
			break;
		}

		if (!line.IsEmpty())
		{
			(void)File::StandardError().Write(line.View());
			(void)File::StandardError().Flush();
		}

		return {};
	};
	CR_TRY_ASSIGN(const SubmitChangeResult result, FromClient(SubmitChange(workspace, connection, options)));
	const Array<OutputLine> lines = DescribeSubmitResult(result);

	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()));
}

CR_DEFINE_APPLET(SubmitApplet)

} // namespace CR::Cli

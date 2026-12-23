// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/StreamApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/Credentials.hpp>
#include <Crumb/Client/History.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Streams.hpp>

namespace CR::Cli {

namespace {

constexpr StringView kStreamUsage =
	"crumb stream create <//Depot/Stream> -From <//Depot/Parent>[@change] [-Description \"...\"] [-Server host:port] [-Json] | "
	"crumb stream list [-Depot <name>] [-All] [-Server host:port] [-Json] | "
	"crumb stream close <//Depot/Stream> [-Server host:port] [-Json] | "
	"crumb stream switch <//Depot/Stream> [-Json]";

Arg<String> gArgStreamFrom("StreamApplet.From", "", "Parent stream root (with optional @change) to branch from");
Arg<String> gArgStreamDescription("StreamApplet.Description", "", "Description for the stream creation change");
Arg<String> gArgStreamDepot("StreamApplet.Depot", "", "Lists streams only in this depot");
Arg<String> gArgStreamServer("StreamApplet.Server", "", "The server, host:port, or the workspace/default server when empty");
Arg<bool> gArgStreamAll("StreamApplet.All", false, "Includes closed streams when listing");
Arg<bool> gArgStreamJson("StreamApplet.Json", false, "Prints one JSON object per line");

Result<Connection> OpenStreamConnection()
{
	if (!gArgStreamServer.Get().IsEmpty())
	{
		CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(gArgStreamServer.Get().View())));
		return FromClient(Connection::Open(gArgStreamServer.Get().View(), token.View()));
	}

	if (Result<Workspace> workspace = FindCurrentWorkspace())
	{
		return FromClient(ConnectWorkspace(*workspace));
	}

	CR_TRY_ASSIGN(const Credentials credentials, Credentials::LoadDefault());
	if (credentials.GetEntries().Size() != 1)
	{
		return CR_MAKE_ERROR("Name the server with -Server host:port, since {} servers have tokens stored", credentials.GetEntries().Size());
	}

	const StringView server = credentials.GetEntries()[0].Server.View();
	CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(server)));
	return FromClient(Connection::Open(server, token.View()));
}

} // namespace

Result<void> StreamApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: {}", kStreamUsage);
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "list"))
	{
		if (words.Size() != 1)
		{
			return CR_MAKE_ERROR("Usage: {}", kStreamUsage);
		}

		CR_TRY_ASSIGN(Connection connection, OpenStreamConnection());
		CR_TRY_ASSIGN(
			const Array<StreamRecord> streams,
			FromClient(ListStreams(connection, gArgStreamDepot.Get().View(), gArgStreamAll.Get())));

		Array<OutputLine> lines;
		lines.Reserve(streams.Size());

		for (const StreamRecord& stream : streams)
		{
			String detail = stream.ParentRoot.IsEmpty()
				? String("root stream")
				: Format("from {}@{}", stream.ParentRoot, static_cast<uint64>(stream.CreatedChange));
			if (stream.bClosed)
			{
				detail.Append(" (closed)");
			}

			lines.PushBack(OutputLine{
				String(stream.bClosed ? "closed" : "stream"),
				stream.Root,
				std::move(detail)});
		}

		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgStreamJson.Get());
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "create"))
	{
		if (words.Size() != 2 || gArgStreamFrom.Get().IsEmpty())
		{
			return CR_MAKE_ERROR("Usage: {}", kStreamUsage);
		}

		StringView parent = gArgStreamFrom.Get().View();
		ChangeId at_change = kHeadChange;
		if (const size_t at = parent.FindLast('@'); at != kInvalidIndex)
		{
			CR_TRY_ASSIGN(at_change, ParseChangeNumber(parent.Substring(at)));
			parent = parent.Substring(0, at);
		}

		CR_TRY_ASSIGN(Connection connection, OpenStreamConnection());
		CreateStreamOptions options;
		options.Root = words[1];
		options.ParentRoot = String(parent);
		options.AtChange = at_change;
		options.Description = gArgStreamDescription.Get();

		CR_TRY_ASSIGN(const CreateStreamClientResult created, FromClient(CreateStream(connection, options)));
		const OutputLine line{
			String("created"),
			created.Stream.Root,
			Format("branched {} file(s) from {} at @{}", created.FileCount, created.Stream.ParentRoot, static_cast<uint64>(created.Change))};
		return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgStreamJson.Get());
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "close"))
	{
		if (words.Size() != 2)
		{
			return CR_MAKE_ERROR("Usage: {}", kStreamUsage);
		}

		CR_TRY_ASSIGN(Connection connection, OpenStreamConnection());
		CR_TRY_ASSIGN(const StreamRecord closed, FromClient(CloseStream(connection, words[1].View())));
		const OutputLine line{String("closed"), closed.Root, String("stream closed")};
		return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgStreamJson.Get());
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "switch"))
	{
		if (words.Size() != 2)
		{
			return CR_MAKE_ERROR("Usage: {}", kStreamUsage);
		}

		CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
		CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));
		TransferOptions transfer = MakeTransferOptions(workspace);
		transfer.pTasks = GetTaskSystem();

		CR_TRY_ASSIGN(
			const SyncFilesResult synced,
			FromClient(SwitchStream(workspace, connection, words[1].View(), transfer)));

		const Array<OutputLine> lines = DescribeSyncResult(synced);
		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgStreamJson.Get());
	}

	return CR_MAKE_ERROR("Usage: {}", kStreamUsage);
}

CR_DEFINE_APPLET(StreamApplet)

} // namespace CR::Cli

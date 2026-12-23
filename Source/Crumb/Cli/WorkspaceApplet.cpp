// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/WorkspaceApplet.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Crumb/Cli/CliSupport.hpp>
#include <Crumb/Client/CreateWorkspace.hpp>
#include <Crumb/Client/Credentials.hpp>
#include <Crumb/Client/ManageWorkspaces.hpp>
#include <Crumb/Client/Session.hpp>
#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>

namespace CR::Cli {

namespace {

constexpr StringView kWorkspaceUsage =
	"crumb workspace create <name> -Stream //Depot/Main [-Root <folder>] [-View \"...;-Temp/...\"] [-Server host:port] [-LineEndings LF|CRLF|Native] | "
	"crumb workspace edit [-View \"...;-Temp/...\"] [-Stream //Depot/Main] [-LineEndings LF|CRLF|Native] | "
	"crumb workspace list [-Owner <user>] [-Stream //Depot/Main] [-Server host:port] [-Json] | "
	"crumb workspace delete <name> [-Force] [-Server host:port]";

Arg<String> gArgWorkspaceStream("WorkspaceApplet.Stream", "", "The stream the workspace is bound to, //Depot/Main");
Arg<String> gArgWorkspaceRoot("WorkspaceApplet.Root", "", "The workspace's folder, the current folder when empty");
Arg<String> gArgWorkspaceServer("WorkspaceApplet.Server", "", "The server, host:port, or the one logged in to when empty");
Arg<String> gArgWorkspaceLineEndings("WorkspaceApplet.LineEndings", "Native", "How Text files are written: LF, CRLF or Native");
Arg<String> gArgWorkspaceView("WorkspaceApplet.View", "", "Semicolon- or newline-separated workspace view rules, e.g. \"...;-Build/...\"");
Arg<String> gArgWorkspaceOwner("WorkspaceApplet.Owner", "", "Lists only this user's workspaces");
Arg<bool> gArgWorkspaceForce("WorkspaceApplet.Force", false, "Deletes a workspace even when it has opened files");
Arg<bool> gArgWorkspaceJson("WorkspaceApplet.Json", false, "Prints one JSON object per line");

Array<String> SplitViewLines(StringView text)
{
	Array<String> lines;
	size_t start = 0;

	while (start <= text.Size())
	{
		size_t end = start;

		while (end < text.Size() && text[end] != ';' && text[end] != '\n' && text[end] != '\r')
		{
			++end;
		}

		const StringView trimmed = text.Substring(start, end - start).Trimmed();

		if (!trimmed.IsEmpty())
		{
			lines.PushBack(String(trimmed));
		}

		start = end + 1;
	}

	return lines;
}

Result<String> ChooseServer()
{
	if (!gArgWorkspaceServer.Get().IsEmpty())
	{
		return gArgWorkspaceServer.Get();
	}

	CR_TRY_ASSIGN(const Credentials credentials, Credentials::LoadDefault());

	if (credentials.GetEntries().Size() != 1)
	{
		return CR_MAKE_ERROR("Name the server with -Server host:port, since {} servers have tokens stored", credentials.GetEntries().Size());
	}

	return credentials.GetEntries()[0].Server;
}

} // namespace

Result<void> WorkspaceApplet::Run()
{
	const Array<String> words = GetPositionalWords();

	if (words.IsEmpty())
	{
		return CR_MAKE_ERROR("Usage: {}", kWorkspaceUsage);
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "list"))
	{
		if (words.Size() != 1)
		{
			return CR_MAKE_ERROR("Usage: {}", kWorkspaceUsage);
		}

		CR_TRY_ASSIGN(const String server, ChooseServer());
		CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(server.View())));
		CR_TRY_ASSIGN(Connection connection, FromClient(Connection::Open(server.View(), token.View())));
		CR_TRY_ASSIGN(
			const Array<WorkspaceRecord> workspaces,
			FromClient(ListWorkspaces(connection, gArgWorkspaceOwner.Get().View(), gArgWorkspaceStream.Get().View())));

		Array<OutputLine> lines;
		lines.Reserve(workspaces.Size());

		for (const WorkspaceRecord& workspace : workspaces)
		{
			lines.PushBack(OutputLine{String("workspace"), workspace.Spec.Name, Format("{} by {}@{} at {}", workspace.Spec.Stream, workspace.OwnerName, workspace.Spec.Host, workspace.Spec.Root)});
		}

		return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgWorkspaceJson.Get());
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "delete"))
	{
		if (words.Size() != 2)
		{
			return CR_MAKE_ERROR("Usage: {}", kWorkspaceUsage);
		}

		CR_TRY_ASSIGN(const String server, ChooseServer());
		CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(server.View())));
		CR_TRY_ASSIGN(Connection connection, FromClient(Connection::Open(server.View(), token.View())));
		CR_TRY_ASSIGN(
			const DeleteWorkspaceResult deleted,
			FromClient(DeleteWorkspace(connection, words[1].View(), gArgWorkspaceForce.Get())));

		const String detail = !deleted.bDeleted           ? String("was already gone")
		                      : deleted.RevertedCount > 0 ? Format("{} opened file(s) reverted on the server; local files kept", deleted.RevertedCount)
		                                                  : String("deleted on the server; local files kept");
		const OutputLine line{String(deleted.bDeleted ? "deleted" : "gone"), words[1], detail};

		return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgWorkspaceJson.Get());
	}

	if (EqualsIgnoreAsciiCase(words[0].View(), "edit"))
	{
		if (words.Size() != 1)
		{
			return CR_MAKE_ERROR("Usage: {}", kWorkspaceUsage);
		}

		CR_TRY_ASSIGN(Workspace workspace, FindCurrentWorkspace());
		CR_TRY_ASSIGN(Connection connection, FromClient(ConnectWorkspace(workspace)));

		UpdateWorkspaceOptions options;

		if (gArgWorkspaceView.IsSet())
		{
			options.View = SplitViewLines(gArgWorkspaceView.Get().View());
		}

		if (gArgWorkspaceLineEndings.IsSet())
		{
			CR_TRY_ASSIGN(options.LineEndings, ParseLineEndings(gArgWorkspaceLineEndings.Get().View()));
		}

		if (gArgWorkspaceStream.IsSet() && !gArgWorkspaceStream.Get().IsEmpty())
		{
			options.Stream = gArgWorkspaceStream.Get();
		}

		if (!options.View.HasValue() && !options.LineEndings.HasValue() && !options.Stream.HasValue())
		{
			return CR_MAKE_ERROR("Provide at least one of -View, -LineEndings, or -Stream. Usage: {}", kWorkspaceUsage);
		}

		CR_TRY_ASSIGN(const WorkspaceRecord updated, FromClient(UpdateWorkspace(workspace, connection, options)));
		const OutputLine line{
			String("updated"),
			updated.Spec.Name,
			Format("{} ({} view rule(s), {})", updated.Spec.Stream, updated.Spec.View.Size(), FormatLineEndings(workspace.GetConfig().LineEndings))};

		return WriteOutputLines(Span<const OutputLine>(&line, 1), gArgWorkspaceJson.Get());
	}

	if (words.Size() != 2 || !EqualsIgnoreAsciiCase(words[0].View(), "create"))
	{
		return CR_MAKE_ERROR("Usage: {}", kWorkspaceUsage);
	}

	if (gArgWorkspaceStream.Get().IsEmpty())
	{
		return CR_MAKE_ERROR("A workspace needs a stream. Usage: {}", kWorkspaceUsage);
	}

	CR_TRY_ASSIGN(const String server, ChooseServer());
	CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(server.View())));
	CR_TRY_ASSIGN(Connection connection, FromClient(Connection::Open(server.View(), token.View())));
	CR_TRY_ASSIGN(const String current, GetCurrentFolder());

	const String raw_root = NormalizeSlashes(gArgWorkspaceRoot.Get().View());

	CreateWorkspaceOptions options;
	options.Name = words[1];
	options.Stream = gArgWorkspaceStream.Get();
	options.Root = raw_root.IsEmpty()                ? current
	               : IsAbsolutePath(raw_root.View()) ? raw_root
	                                                 : CollapseDotSegments(JoinPath(current.View(), raw_root.View()).View());

	CR_TRY_ASSIGN(options.LineEndings, ParseLineEndings(gArgWorkspaceLineEndings.Get().View()));

	if (!gArgWorkspaceView.Get().IsEmpty())
	{
		options.View = SplitViewLines(gArgWorkspaceView.Get().View());
	}

	CR_TRY_ASSIGN(const CreateWorkspaceResult result, FromClient(CreateWorkspace(connection, options)));

	const Array<OutputLine> lines = DescribeCreatedWorkspace(result);
	return WriteOutputLines(Span<const OutputLine>(lines.Data(), lines.Size()), gArgWorkspaceJson.Get());
}

CR_DEFINE_APPLET(WorkspaceApplet)

} // namespace CR::Cli

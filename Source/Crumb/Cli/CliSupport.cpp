// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/CliSupport.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Reflection/EnumFormat.hpp>
#include <Crumb/Client/Credentials.hpp>
#include <Crumb/Client/Session.hpp>

#include <filesystem>
#include <string>
#include <system_error>

namespace CR::Cli {

Result<String> GetCurrentFolder()
{
	std::error_code error;
	const std::filesystem::path current = std::filesystem::current_path(error);

	if (error)
	{
		return CR_MAKE_ERROR("The current folder can't be read");
	}

	const std::u8string text = current.generic_u8string();

	return String(StringView(reinterpret_cast<const char*>(text.data()), text.size()));
}

Result<> SetCurrentFolder(StringView folder)
{
	std::error_code error;
	std::filesystem::current_path(
		std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(folder.Data()), folder.Size())),
		error);

	if (error)
	{
		return CR_MAKE_ERROR("Can't make {} the current folder", folder);
	}

	return {};
}

Result<Workspace> FindCurrentWorkspace()
{
	CR_TRY_ASSIGN(const String folder, GetCurrentFolder());

	return Workspace::Find(folder.View());
}

Result<Connection> OpenServerConnection(StringView server)
{
	String chosen(server);

	if (chosen.IsEmpty())
	{
		if (const Result<Workspace> workspace = FindCurrentWorkspace())
		{
			return FromClient(ConnectWorkspace(*workspace));
		}

		CR_TRY_ASSIGN(const Credentials credentials, Credentials::LoadDefault());

		if (credentials.GetEntries().Size() != 1)
		{
			return CR_MAKE_ERROR("Name the server with -Server host:port, since {} servers have tokens stored", credentials.GetEntries().Size());
		}

		chosen = credentials.GetEntries()[0].Server;
	}

	CR_TRY_ASSIGN(const String token, FromClient(FindServerToken(chosen.View())));

	return FromClient(Connection::Open(chosen.View(), token.View()));
}

Array<String> GetPositionalWords()
{
	Array<String> words;

	for (const String& word : GetPositionalArgs())
	{
		words.PushBack(word);
	}

	return words;
}

TransferOptions MakeTransferOptions(const Workspace& workspace)
{
	TransferOptions options;
	options.MaxConnections = workspace.GetConfig().TransferConnections;

	return options;
}

Result<> WriteOutput(StringView text)
{
	return File::StandardOutput().Write(text);
}

Result<> WriteOutputLines(Span<const OutputLine> lines, bool json)
{
	return WriteOutput(FormatOutputLines(lines, json).View());
}

Error ToCommandError(const RemoteError& error)
{
	if (error.IsFromServer())
	{
		return Error(Format("{} ({})", error.Message(), error.Code()));
	}

	return Error(String(error.Message()));
}

} // namespace CR::Cli

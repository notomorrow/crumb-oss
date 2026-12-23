// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Cli/CliSupport.hpp>

#include <Core/Args/Arg.hpp>
#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/Reflection/EnumFormat.hpp>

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

Result<Workspace> FindCurrentWorkspace()
{
	CR_TRY_ASSIGN(const String folder, GetCurrentFolder());

	return Workspace::Find(folder.View());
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

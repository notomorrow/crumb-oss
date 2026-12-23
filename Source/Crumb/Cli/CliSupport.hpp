// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Crumb/Cli/CliOutput.hpp>
#include <Crumb/Client/Connection.hpp>
#include <Crumb/Client/Transfer.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>

namespace CR::Cli {

Result<String> GetCurrentFolder();
Result<> SetCurrentFolder(StringView folder);

Result<Workspace> FindCurrentWorkspace();

Result<Connection> OpenServerConnection(StringView server);

Array<String> GetPositionalWords();

TransferOptions MakeTransferOptions(const Workspace& workspace);

Result<> WriteOutput(StringView text);

Result<> WriteOutputLines(Span<const OutputLine> lines, bool json = false);

Error ToCommandError(const RemoteError& error);

template <typename T>
Result<T> FromClient(ClientResult<T>&& result)
{
	if (!result)
	{
		return ToCommandError(result.error());
	}

	if constexpr (std::is_void_v<T>)
	{
		return {};
	}
	else
	{
		return std::move(*result);
	}
}

} // namespace CR::Cli

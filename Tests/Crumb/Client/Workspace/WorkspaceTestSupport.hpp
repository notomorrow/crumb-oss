// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Client/Workspace/WorkspaceConfig.hpp>

#include <filesystem>
#include <string>
#include <system_error>

namespace CR {


inline WorkspaceConfig MakeTestConfig(ELineEndings line_endings = ELineEndings::Native)
{
	WorkspaceConfig config;
	config.Server = "localhost:2786";
	config.Name = "test-workspace";
	config.Stream = "//Game/Main";
	(void)config.View.AddLine("...");
	config.LineEndings = line_endings;

	return config;
}


inline bool WriteTestFile(StringView path, StringView text)
{
	const StringView folder = FolderOf(path);

	if (!folder.IsEmpty() && !CreateFolders(folder).has_value())
	{
		return false;
	}

	return WriteFileFlushed(path, ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size()))
	    .has_value();
}


inline String ReadTestFile(StringView path)
{
	Result<ByteBuffer> bytes = ReadFileBytes(path);

	if (!bytes)
	{
		return String();
	}

	return StringView(reinterpret_cast<const char*>(bytes->Data()), bytes->Size());
}


inline ConstByteView TextBytes(StringView text)
{
	return ConstByteView(reinterpret_cast<const std::byte*>(text.Data()), text.Size());
}


inline bool IsExecutableFile(StringView path)
{
	std::error_code error;
	const std::filesystem::perms perms = std::filesystem::status(
											 std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.Data()), path.Size())),
											 error)
	                                         .permissions();

	return !error && (perms & std::filesystem::perms::owner_exec) != std::filesystem::perms::none;
}

} // namespace CR

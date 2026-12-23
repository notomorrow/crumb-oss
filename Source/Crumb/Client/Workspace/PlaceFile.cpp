// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Client/Workspace/PlaceFile.hpp>

#include <Core/Format.hpp>
#include <Core/IO/File.hpp>
#include <Core/IO/FileSystem.hpp>
#include <Core/IO/Path.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Memory/Memory.hpp>
#include <Crumb/Client/Workspace/Workspace.hpp>
#include <Crumb/Common/Depot/DepotPath.hpp>
#include <Crumb/Common/Text/LineEndings.hpp>

#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

namespace CR {

namespace {

constexpr size_t kConvertWindowSize = 1 * kMiB;

std::filesystem::path ToFileSystemPath(StringView text)
{
	return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.Data()), text.Size()));
}

Result<> CheckNoSymlinkEscape(const Workspace& workspace, StringView stream_path)
{
	String current(workspace.GetRoot());
	size_t start = 0;

	while (start < stream_path.Size())
	{
		const size_t slash = stream_path.Find('/', start);
		const StringView segment =
			slash == kInvalidIndex ? stream_path.Substring(start) : stream_path.Substring(start, slash - start);

		if (!segment.IsEmpty())
		{
			current = JoinPath(current.View(), segment);
			std::error_code error;
			const std::filesystem::file_status status =
				std::filesystem::symlink_status(ToFileSystemPath(current.View()), error);

			if (!error && status.type() == std::filesystem::file_type::symlink)
			{
				return CR_MAKE_ERROR("Refusing to traverse symbolic link at {}", current);
			}
		}

		if (slash == kInvalidIndex)
		{
			break;
		}

		start = slash + 1;
	}

	return {};
}

Result<> WriteWithCrLf(StringView from, StringView to)
{
	File input;
	CR_TRY(input.Open(from, File::EModType::Read, File::EDataType::Binary));
	File output;
	CR_TRY(output.Open(to, File::EModType::Write, File::EDataType::Binary));
	ByteBuffer window(kConvertWindowSize, false);
	ByteBuffer converted(kConvertWindowSize * 2, false);

	for (;;)
	{
		CR_TRY_ASSIGN(const uint64 count, input.ReadRaw(window.Data(), window.Size()));

		if (count == 0)
		{
			break;
		}

		const char* text = reinterpret_cast<const char*>(window.Data());
		char* out = reinterpret_cast<char*>(converted.Data());
		size_t written = 0;
		size_t start = 0;

		for (;;)
		{
			const void* found = std::memchr(text + start, '\n', static_cast<size_t>(count) - start);

			if (found == nullptr)
			{
				break;
			}

			const size_t line_feed = static_cast<size_t>(static_cast<const char*>(found) - text);
			Memory::Copy(out + written, text + start, line_feed - start);
			written += line_feed - start;
			out[written++] = '\r';
			out[written++] = '\n';
			start = line_feed + 1;
		}

		Memory::Copy(out + written, text + start, static_cast<size_t>(count) - start);
		written += static_cast<size_t>(count) - start;
		CR_TRY(output.WriteRaw(out, written));
	}

	CR_TRY(output.Flush());

	return output.Close();
}

Result<PlacedFile> FinishAndRename(
	StringView path,
	StringView local_path,
	const FileType& type,
	Optional<int64> write_time)
{
	CR_TRY(SetFileExecutable(path, type.HasFlag(EFileTypeFlags::Executable)));

	if (write_time.HasValue())
	{
		CR_TRY(SetWriteTime(path, *write_time));
	}

	CR_TRY(SetFileReadOnly(path, !type.HasFlag(EFileTypeFlags::Writable)));

	const StringView folder = FolderOf(local_path);

	if (!folder.IsEmpty())
	{
		Result<> created = CreateFolders(folder);

		if (!created)
		{
			return CR_MAKE_ERROR(
				"Can't make the folder for {}, which a file in the workspace may be in the way of: {}",
				local_path,
				created.error().Message());
		}
	}

	if (FolderExists(local_path))
	{
		return CR_MAKE_ERROR("Can't put a file at {}, where there is a folder", local_path);
	}

	CR_TRY(RenameFile(path, local_path));

	PlacedFile placed;
	CR_TRY_ASSIGN(placed.Size, GetFileSize(local_path));
	CR_TRY_ASSIGN(placed.WriteTime, GetWriteTime(local_path));

	return placed;
}

void DiscardTemp(StringView path)
{
	if (FileExists(path))
	{
		(void)SetFileReadOnly(path, false);
		(void)RemoveFile(path);
	}
}

void RemoveEmptyFoldersAbove(const Workspace& workspace, StringView local_path)
{
	const StringView root = workspace.GetRoot();
	String folder(local_path);

	for (;;)
	{
		const StringView parent = FolderOf(folder.View());

		if (parent.Size() <= root.Size() + 1)
		{
			break;
		}

		folder = parent.Substring(0, parent.Size() - 1);
		std::error_code error;
		const std::filesystem::path path = ToFileSystemPath(folder.View());

		if (!std::filesystem::is_empty(path, error) || error || !std::filesystem::remove(path, error) || error)
		{
			break;
		}
	}
}

} // namespace

Result<PlacedFile> PlaceFile(
	const Workspace& workspace,
	StringView temp_path,
	StringView stream_path,
	const FileType& type,
	Optional<int64> write_time)
{
	Result<String> local_path = workspace.ToLocalPath(stream_path);

	if (!local_path)
	{
		DiscardTemp(temp_path);

		return std::unexpected(local_path.error());
	}

	if (Result<> safe = CheckNoSymlinkEscape(workspace, stream_path); !safe)
	{
		DiscardTemp(temp_path);

		return std::unexpected(safe.error());
	}

	const bool convert = type.Base == EFileTypeBase::Text &&
	                     ResolveLineEndings(workspace.GetConfig().LineEndings) == ELineEndings::CRLF;

	if (!convert)
	{
		Result<PlacedFile> placed = FinishAndRename(temp_path, local_path->View(), type, write_time);
		DiscardTemp(temp_path);

		return placed;
	}

	const String converted_path = workspace.MakeTempPath();
	Result<> converted = WriteWithCrLf(temp_path, converted_path.View());
	DiscardTemp(temp_path);

	if (!converted)
	{
		DiscardTemp(converted_path.View());

		return std::unexpected(converted.error());
	}

	Result<PlacedFile> placed = FinishAndRename(converted_path.View(), local_path->View(), type, write_time);
	DiscardTemp(converted_path.View());

	return placed;
}

Result<bool> RemoveWorkspaceFile(const Workspace& workspace, StringView stream_path)
{
	CR_TRY_ASSIGN(const String local_path, workspace.ToLocalPath(stream_path));
	CR_TRY(CheckNoSymlinkEscape(workspace, stream_path));

	if (!FileExists(local_path.View()))
	{
		return false;
	}

	const Result<bool> was_read_only = IsFileReadOnly(local_path.View());
	(void)SetFileReadOnly(local_path.View(), false);

	if (!RemoveFile(local_path.View()))
	{
		if (was_read_only.has_value() && *was_read_only)
		{
			(void)SetFileReadOnly(local_path.View(), true);
		}

		return CR_MAKE_ERROR("Can't delete {}", local_path);
	}

	RemoveEmptyFoldersAbove(workspace, local_path.View());

	return true;
}

Result<bool> MoveWorkspaceFile(const Workspace& workspace, StringView from_stream_path, StringView to_stream_path)
{
	CR_TRY_ASSIGN(const String from, workspace.ToLocalPath(from_stream_path));
	CR_TRY_ASSIGN(const String to, workspace.ToLocalPath(to_stream_path));
	CR_TRY(CheckNoSymlinkEscape(workspace, from_stream_path));
	CR_TRY(CheckNoSymlinkEscape(workspace, to_stream_path));

	if (!FileExists(from.View()))
	{
		return false;
	}

	const StringView folder = FolderOf(to.View());

	if (!folder.IsEmpty())
	{
		CR_TRY(CreateFolders(folder));
	}

	const bool case_only = FoldPathCase(from_stream_path) == FoldPathCase(to_stream_path);

	if (case_only && from != to)
	{
		const String temp = workspace.MakeTempPath();
		CR_TRY(RenameFile(from.View(), temp.View()));
		Result<> moved = RenameFile(temp.View(), to.View());

		if (!moved)
		{
			(void)RenameFile(temp.View(), from.View());

			return std::unexpected(std::move(moved.error()));
		}
	}
	else if (from != to)
	{
		CR_TRY(RenameFile(from.View(), to.View()));
	}

	CR_TRY(SetFileReadOnly(to.View(), false));

	if (!case_only)
	{
		RemoveEmptyFoldersAbove(workspace, from.View());
	}

	return true;
}

Result<> MakeWritable(const Workspace& workspace, StringView stream_path)
{
	CR_TRY_ASSIGN(const String local_path, workspace.ToLocalPath(stream_path));
	CR_TRY(CheckNoSymlinkEscape(workspace, stream_path));

	return SetFileReadOnly(local_path.View(), false);
}

Result<> MakeReadOnly(const Workspace& workspace, StringView stream_path, const FileType& type)
{
	CR_TRY_ASSIGN(const String local_path, workspace.ToLocalPath(stream_path));
	CR_TRY(CheckNoSymlinkEscape(workspace, stream_path));

	return SetFileReadOnly(local_path.View(), !type.HasFlag(EFileTypeFlags::Writable));
}

} // namespace CR

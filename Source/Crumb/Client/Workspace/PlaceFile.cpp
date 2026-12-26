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
#include <Core/Threads/LockGuard.hpp>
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

Result<> CheckNoSymlinkEscape(
	const Workspace& workspace,
	StringView stream_path,
	StringView local_path,
	VerifiedFolderCache* folder_cache,
	bool& out_folder_verified,
	bool& out_is_folder)
{
	out_folder_verified = false;
	out_is_folder = false;

	const size_t last_slash = stream_path.FindLast('/');

	if (last_slash != kInvalidIndex && folder_cache != nullptr)
	{
		const String folded_folder = FoldPathCase(stream_path.Substring(0, last_slash));

		if (folder_cache->Contains(folded_folder.View()))
		{
			out_folder_verified = true;
			std::error_code error;
			const std::filesystem::file_status status =
				std::filesystem::symlink_status(ToFileSystemPath(local_path), error);

			if (!error)
			{
				if (status.type() == std::filesystem::file_type::symlink)
				{
					return CR_MAKE_ERROR("Refusing to traverse symbolic link at {}", local_path);
				}

				if (status.type() == std::filesystem::file_type::directory)
				{
					out_is_folder = true;
				}
			}

			return {};
		}
	}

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

			if (!error)
			{
				if (status.type() == std::filesystem::file_type::symlink)
				{
					return CR_MAKE_ERROR("Refusing to traverse symbolic link at {}", current);
				}

				if (slash == kInvalidIndex && status.type() == std::filesystem::file_type::directory)
				{
					out_is_folder = true;
				}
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

Result<> CheckNoSymlinkEscape(const Workspace& workspace, StringView stream_path)
{
	bool folder_verified = false;
	bool is_folder = false;

	return CheckNoSymlinkEscape(workspace, stream_path, StringView(), nullptr, folder_verified, is_folder);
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

	return output.Close();
}

Result<> WriteBytesWithCrLf(ConstByteView bytes, StringView to, uint64& out_size)
{
	if (bytes.IsEmpty())
	{
		out_size = 0;

		return WriteFileBytes(to, ConstByteView());
	}

	const char* text = reinterpret_cast<const char*>(bytes.Data());
	size_t line_feeds = 0;
	size_t scan = 0;

	while (scan < bytes.Size())
	{
		const void* found = std::memchr(text + scan, '\n', bytes.Size() - scan);

		if (found == nullptr)
		{
			break;
		}

		++line_feeds;
		scan = static_cast<size_t>(static_cast<const char*>(found) - text) + 1;
	}

	if (line_feeds == 0)
	{
		out_size = bytes.Size();

		return WriteFileBytes(to, bytes);
	}

	ByteBuffer converted(bytes.Size() + line_feeds, false);
	char* out = reinterpret_cast<char*>(converted.Data());
	size_t written = 0;
	size_t start = 0;

	for (;;)
	{
		const void* found = std::memchr(text + start, '\n', bytes.Size() - start);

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

	Memory::Copy(out + written, text + start, bytes.Size() - start);
	written += bytes.Size() - start;
	out_size = written;

	return WriteFileBytes(to, converted.ToByteView());
}

Result<PlacedFile> FinishAndRename(
	StringView path,
	StringView local_path,
	StringView stream_path,
	const FileType& type,
	Optional<int64> write_time,
	bool folder_verified,
	bool is_folder,
	VerifiedFolderCache* folder_cache,
	Optional<uint64> known_size)
{
	CR_TRY(SetFileExecutable(path, type.HasFlag(EFileTypeFlags::Executable)));

	if (write_time.HasValue())
	{
		CR_TRY(SetWriteTime(path, *write_time));
	}

	CR_TRY(SetFileReadOnly(path, !type.HasFlag(EFileTypeFlags::Writable)));

	if (!folder_verified)
	{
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

			if (folder_cache != nullptr)
			{
				const size_t last_slash = stream_path.FindLast('/');

				if (last_slash != kInvalidIndex)
				{
					folder_cache->Insert(FoldPathCase(stream_path.Substring(0, last_slash)));
				}
			}
		}
	}

	if (is_folder)
	{
		return CR_MAKE_ERROR("Can't put a file at {}, where there is a folder", local_path);
	}

	CR_TRY(RenameFile(path, local_path, false));

	PlacedFile placed;

	if (known_size.HasValue())
	{
		placed.Size = *known_size;
	}
	else
	{
		CR_TRY_ASSIGN(placed.Size, GetFileSize(local_path));
	}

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

bool VerifiedFolderCache::Contains(StringView folded_folder) const
{
	UniqueLock lock(mLock);

	return mFolders.Contains(folded_folder);
}

void VerifiedFolderCache::Insert(String folded_folder)
{
	UniqueLock lock(mLock);
	mFolders.Insert(std::move(folded_folder));
}

Result<PlacedFile> PlaceFile(
	const Workspace& workspace,
	StringView temp_path,
	StringView stream_path,
	const FileType& type,
	Optional<int64> write_time,
	VerifiedFolderCache* folder_cache)
{
	Result<String> local_path = workspace.ToLocalPath(stream_path);

	if (!local_path)
	{
		DiscardTemp(temp_path);

		return std::unexpected(local_path.error());
	}

	bool folder_verified = false;
	bool is_folder = false;

	if (Result<> safe =
	        CheckNoSymlinkEscape(workspace, stream_path, local_path->View(), folder_cache, folder_verified, is_folder);
	    !safe)
	{
		DiscardTemp(temp_path);

		return std::unexpected(safe.error());
	}

	const bool convert = type.Base == EFileTypeBase::Text &&
	                     ResolveLineEndings(workspace.GetConfig().LineEndings) == ELineEndings::CRLF;

	if (!convert)
	{
		Result<PlacedFile> placed = FinishAndRename(
			temp_path,
			local_path->View(),
			stream_path,
			type,
			write_time,
			folder_verified,
			is_folder,
			folder_cache,
			{});

		if (!placed)
		{
			DiscardTemp(temp_path);
		}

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

	Result<PlacedFile> placed = FinishAndRename(
		converted_path.View(),
		local_path->View(),
		stream_path,
		type,
		write_time,
		folder_verified,
		is_folder,
		folder_cache,
		{});

	if (!placed)
	{
		DiscardTemp(converted_path.View());
	}

	return placed;
}

Result<PlacedFile> PlaceFileBytes(
	const Workspace& workspace,
	ConstByteView bytes,
	StringView stream_path,
	const FileType& type,
	Optional<int64> write_time,
	VerifiedFolderCache* folder_cache)
{
	CR_TRY_ASSIGN(const String local_path, workspace.ToLocalPath(stream_path));
	bool folder_verified = false;
	bool is_folder = false;
	CR_TRY(CheckNoSymlinkEscape(workspace, stream_path, local_path.View(), folder_cache, folder_verified, is_folder));

	const String temp_path = workspace.MakeTempPath();
	const bool convert = type.Base == EFileTypeBase::Text &&
	                     ResolveLineEndings(workspace.GetConfig().LineEndings) == ELineEndings::CRLF;
	uint64 written_size = bytes.Size();
	Result<> written =
		convert ? WriteBytesWithCrLf(bytes, temp_path.View(), written_size) : WriteFileBytes(temp_path.View(), bytes);

	if (!written)
	{
		DiscardTemp(temp_path.View());

		return std::unexpected(written.error());
	}

	Result<PlacedFile> placed = FinishAndRename(
		temp_path.View(),
		local_path.View(),
		stream_path,
		type,
		write_time,
		folder_verified,
		is_folder,
		folder_cache,
		written_size);

	if (!placed)
	{
		DiscardTemp(temp_path.View());
	}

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
		CR_TRY(RenameFile(from.View(), temp.View(), false));
		Result<> moved = RenameFile(temp.View(), to.View(), false);

		if (!moved)
		{
			(void)RenameFile(temp.View(), from.View(), false);

			return std::unexpected(std::move(moved.error()));
		}
	}
	else if (from != to)
	{
		CR_TRY(RenameFile(from.View(), to.View(), false));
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

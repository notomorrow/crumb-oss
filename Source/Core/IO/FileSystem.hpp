// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {

struct FileEntry
{
	String Path;
	int64 WriteTime = 0;
};

enum class EFolderEntry : uint8
{
	File,
	Folder,
	Link,
};

struct FolderEntry
{
	String Name;
	EFolderEntry Kind = EFolderEntry::File;
};

struct ListedFile
{
	String Path;
	uint64 Size = 0;
	int64 WriteTime = 0;
};

bool FileExists(StringView path);

bool FolderExists(StringView path);

bool IsLink(StringView path);

Result<> CreateFolders(StringView path);

Result<> CopyFolder(StringView from, StringView to);

Result<> RenameFile(StringView from, StringView to, bool sync_parent = true);

Result<> MoveWithoutReplacing(StringView from, StringView to);

Result<> SyncFolder(StringView path);

bool RemoveFile(StringView path);

bool IsFileInUse(StringView path);

Result<int64> GetWriteTime(StringView path);

int64 GetSecondsSinceWriteTime(int64 write_time);

Result<> SetWriteTime(StringView path, int64 write_time);

Result<> ListFilesWithSuffix(StringView root, StringView suffix, Array<FileEntry>& out_files);

Result<> ListFolder(StringView path, Array<FolderEntry>& out_entries);

Result<> ListFiles(StringView root, Span<const StringView> skipped_folder_names, Array<ListedFile>& out_files);

Result<> ListFilesEntering(
	StringView root,
	FunctionRef<bool(StringView relative_path)> enters_folder,
	Array<ListedFile>& out_files);

Result<uint64> GetFileSize(StringView path);

Result<> RemoveFolder(StringView path);

Result<> SetFileReadOnly(StringView path, bool read_only);

Result<bool> IsFileReadOnly(StringView path);

Result<> SetFileExecutable(StringView path, bool executable);

Result<ByteBuffer> ReadFileBytes(StringView path, uint64 offset = 0, uint64 max_size = ~uint64(0));

Result<> ReadFileHeaderAndBody(
	StringView path,
	void* out_header,
	uint64 header_size,
	ByteBuffer& out_body,
	uint64 max_body_size);

Result<> WriteFileBytes(StringView path, ConstByteView first, ConstByteView second = ConstByteView());

Result<> WriteFileFlushed(StringView path, ConstByteView first, ConstByteView second = ConstByteView());

Result<> WriteFileAtomically(StringView path, ConstByteView first, ConstByteView second = ConstByteView());

Result<> WriteTextFileAtomically(StringView path, StringView text);

Result<String> GetUserConfigFolder();

Result<String> GetUserCacheFolder();

} // namespace CR

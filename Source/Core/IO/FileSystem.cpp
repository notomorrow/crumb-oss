// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/FileSystem.hpp>

#include <Core/Format.hpp>
#include <Core/Function.hpp>
#include <Core/IO/Path.hpp>
#include <Core/IO/WidePath.hpp>
#include <Core/Memory/Memory.hpp>
#include <Core/Utilities/UUID.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <string>
#include <system_error>

#if defined(_WIN32)
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#else
#	include <fcntl.h>
#	include <sys/stat.h>
#	include <unistd.h>
#endif

namespace CR {

namespace {

std::filesystem::path ToPath(StringView text)
{
#if defined(_WIN32)
	if (const Result<Array<wchar_t>> wide = ToWidePath(text); wide)
	{
		return std::filesystem::path(wide->Data());
	}
#endif

	return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.Data()), text.Size()));
}

bool TryToText(const std::filesystem::path& path, String& out_text)
{
#if defined(_WIN32)
	const auto& native = path.native();
	Result<String> text = WideToUtf8(Span<const wchar_t>(native.data(), native.size()));

	if (!text)
	{
		return false;
	}

	out_text = std::move(*text);
#else
	const std::u8string text = path.u8string();
	out_text = String(StringView(reinterpret_cast<const char*>(text.data()), text.size()));
#endif

	return true;
}

bool IsLinkType(std::filesystem::file_type type)
{
#if defined(_WIN32)
	if (type == std::filesystem::file_type::junction)
	{
		return true;
	}
#endif

	return type == std::filesystem::file_type::symlink;
}

Result<> CheckPath(StringView path)
{
	if (!IsUsablePath(path))
	{
		return Error("The path is not valid UTF-8, or has a null character");
	}

	return {};
}

#if defined(_WIN32)

Result<String> ReadFolderVariable(const wchar_t* name)
{
	wchar_t buffer[MAX_PATH];
	const DWORD length = GetEnvironmentVariableW(name, buffer, MAX_PATH);

	if (length == 0 || length >= MAX_PATH)
	{
		CR_TRY_ASSIGN(const String text, WideToUtf8(Span<const wchar_t>(name, std::wcslen(name))));

		return CR_MAKE_ERROR("{} is not set", text);
	}

	CR_TRY_ASSIGN(const String folder, WideToUtf8(Span<const wchar_t>(buffer, length)));

	return NormalizeSlashes(folder.View());
}

constexpr DWORD kRenameFlagIgnoreReadOnlyAttribute = 0x00000040;

DWORD RetryWhileInUse(FunctionRef<bool()> attempt)
{
	constexpr int32 kAttempts = 100;
	DWORD last_error = 0;

	for (int32 count = 0; count < kAttempts; ++count)
	{
		if (attempt())
		{
			return 0;
		}

		last_error = GetLastError();

		if (last_error != ERROR_ACCESS_DENIED && last_error != ERROR_SHARING_VIOLATION)
		{
			break;
		}

		Sleep(2);
	}

	return last_error;
}

DWORD RenameWithPosixSemantics(const wchar_t* from, const wchar_t* to)
{
	const HANDLE file = CreateFileW(
		from,
		DELETE | SYNCHRONIZE,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS,
		nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		return GetLastError();
	}

	const size_t name_size = std::wcslen(to);
	const size_t info_size = offsetof(FILE_RENAME_INFO, FileName) + (name_size + 1) * sizeof(wchar_t);
	uint64 stack_storage[128];
	Array<uint64> heap_storage;
	FILE_RENAME_INFO* info = nullptr;

	if (info_size <= sizeof(stack_storage))
	{
		info = reinterpret_cast<FILE_RENAME_INFO*>(stack_storage);
	}
	else
	{
		heap_storage.Resize((info_size + sizeof(uint64) - 1) / sizeof(uint64), 0);
		info = reinterpret_cast<FILE_RENAME_INFO*>(heap_storage.Data());
	}

	const DWORD flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
	info->Flags = flags | kRenameFlagIgnoreReadOnlyAttribute;
	info->RootDirectory = nullptr;
	info->FileNameLength = static_cast<DWORD>(name_size * sizeof(wchar_t));
	Memory::Copy(info->FileName, to, (name_size + 1) * sizeof(wchar_t));

	const bool renamed = SetFileInformationByHandle(file, FileRenameInfoEx, info, static_cast<DWORD>(info_size)) != 0;
	const DWORD error = renamed ? 0 : GetLastError();
	CloseHandle(file);

	return error;
}

bool IsPosixRenameUnsupported(DWORD error)
{
	return error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION;
}

bool WriteAll(HANDLE file, ConstByteView bytes)
{
	size_t written_total = 0;

	while (written_total < bytes.Size())
	{
		DWORD written = 0;
		const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.Size() - written_total, size_t(1) << 30));

		if (WriteFile(file, bytes.Data() + written_total, chunk, &written, nullptr) == 0 || written == 0)
		{
			return false;
		}

		written_total += written;
	}

	return true;
}

#else

bool WriteAll(int file, ConstByteView bytes)
{
	size_t written_total = 0;

	while (written_total < bytes.Size())
	{
		const ssize_t written = write(file, bytes.Data() + written_total, bytes.Size() - written_total);

		if (written < 0 && errno == EINTR)
		{
			continue;
		}

		if (written <= 0)
		{
			return false;
		}

		written_total += static_cast<size_t>(written);
	}

	return true;
}

#endif

} // namespace

bool FileExists(StringView path)
{
	if (!CheckPath(path))
	{
		return false;
	}

	std::error_code error;

	return std::filesystem::is_regular_file(ToPath(path), error);
}

bool FolderExists(StringView path)
{
	if (!CheckPath(path))
	{
		return false;
	}

	std::error_code error;
	return std::filesystem::is_directory(ToPath(path), error);
}

bool IsLink(StringView path)
{
	if (!CheckPath(path))
	{
		return false;
	}

	std::error_code error;

	return IsLinkType(std::filesystem::symlink_status(ToPath(path), error).type());
}

Result<> CreateFolders(StringView path)
{
	CR_TRY(CheckPath(path));

	std::error_code error;
	std::filesystem::create_directories(ToPath(path), error);

	if (error)
	{
		return Error(Format("Can't create folder {}", path));
	}

	return {};
}

Result<> CopyFolder(StringView from, StringView to)
{
	CR_TRY(CheckPath(from));
	CR_TRY(CheckPath(to));

	std::error_code error;
	std::filesystem::copy_options options =
		std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing;
#if !defined(_WIN32)
	options |= std::filesystem::copy_options::copy_symlinks;
#endif
	std::filesystem::copy(ToPath(from), ToPath(to), options, error);

	if (error)
	{
		return Error(Format("Can't copy folder {} to {}", from, to));
	}

	return {};
}

Result<> MoveWithoutReplacing(StringView from, StringView to)
{
	CR_TRY(CheckPath(from));
	CR_TRY(CheckPath(to));

#if defined(_WIN32)
	CR_TRY_ASSIGN(const Array<wchar_t> wide_from, ToWidePath(from));
	CR_TRY_ASSIGN(const Array<wchar_t> wide_to, ToWidePath(to));

	if (MoveFileExW(wide_from.Data(), wide_to.Data(), 0) == 0)
	{
		return Error(Format("Can't move {} to {} (error {})", from, to, static_cast<uint32>(GetLastError())));
	}
#else
	std::error_code error;

	if (std::filesystem::symlink_status(ToPath(to), error).type() != std::filesystem::file_type::not_found)
	{
		return Error(Format("Can't move {} to {}, which exists", from, to));
	}

	std::filesystem::rename(ToPath(from), ToPath(to), error);

	if (error)
	{
		return Error(Format("Can't move {} to {}", from, to));
	}
#endif

	return {};
}

Result<> RenameFile(StringView from, StringView to, bool sync_parent)
{
	CR_TRY(CheckPath(from));
	CR_TRY(CheckPath(to));

#if defined(_WIN32)
	CR_TRY_ASSIGN(const Array<wchar_t> wide_from, ToWidePath(from));
	CR_TRY_ASSIGN(const Array<wchar_t> wide_to, ToWidePath(to));
	bool posix_unsupported = false;
	DWORD last_error = RetryWhileInUse([&] {
		const DWORD error = RenameWithPosixSemantics(wide_from.Data(), wide_to.Data());
		posix_unsupported = IsPosixRenameUnsupported(error);
		SetLastError(error);

		return error == 0 || posix_unsupported;
	});

	if (last_error == 0 && posix_unsupported)
	{
		const DWORD target_attributes = GetFileAttributesW(wide_to.Data());

		if (target_attributes != INVALID_FILE_ATTRIBUTES && (target_attributes & FILE_ATTRIBUTE_READONLY) != 0)
		{
			(void)SetFileAttributesW(wide_to.Data(), target_attributes & ~DWORD(FILE_ATTRIBUTE_READONLY));
		}

		const DWORD move_flags =
			MOVEFILE_REPLACE_EXISTING | (sync_parent ? DWORD(MOVEFILE_WRITE_THROUGH) : DWORD(0));
		last_error = RetryWhileInUse([&] {
			return MoveFileExW(wide_from.Data(), wide_to.Data(), move_flags) != 0;
		});
	}

	if (last_error != 0)
	{
		return Error(Format("Can't move {} to {} (error {})", from, to, static_cast<uint32>(last_error)));
	}

	return {};
#else
	std::error_code error;
	std::filesystem::rename(ToPath(from), ToPath(to), error);

	if (error)
	{
		return Error(Format("Can't move {} to {}", from, to));
	}

	if (!sync_parent)
	{
		return {};
	}

	String folder;
	(void)TryToText(ToPath(to).parent_path(), folder);

	if (folder.IsEmpty())
	{
		folder = ".";
	}

	const int descriptor = open(folder.CStr(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	if (descriptor >= 0)
	{
		(void)fsync(descriptor);
		(void)close(descriptor);
	}

	return {};
#endif
}

Result<> SyncFolder(StringView path)
{
	CR_TRY(CheckPath(path));

#if defined(_WIN32)
	return {};
#else
	const String text(path);
	const int descriptor = open(text.CStr(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	if (descriptor < 0)
	{
		return Error(Format("Can't open the folder {}", path));
	}

	const bool ok = fsync(descriptor) == 0;
	(void)close(descriptor);

	if (!ok)
	{
		return Error(Format("Can't flush the folder {}", path));
	}

	return {};
#endif
}

bool RemoveFile(StringView path)
{
	if (!CheckPath(path))
	{
		return false;
	}

	std::error_code error;

	return std::filesystem::remove(ToPath(path), error);
}

bool IsFileInUse(StringView path)
{
	if (!CheckPath(path))
	{
		return false;
	}

#if defined(_WIN32)
	const Result<Array<wchar_t>> wide = ToWidePath(path);

	if (!wide)
	{
		return false;
	}

	const HANDLE file = CreateFileW(
		wide->Data(),
		FILE_WRITE_DATA,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_FLAG_OPEN_REPARSE_POINT,
		nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		return GetLastError() == ERROR_SHARING_VIOLATION;
	}

	CloseHandle(file);

	return false;
#else
	const int file = ::open(String(path).CStr(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);

	if (file < 0)
	{
		return errno == ETXTBSY;
	}

	::close(file);

	return false;
#endif
}

Result<int64> GetWriteTime(StringView path)
{
	CR_TRY(CheckPath(path));

	std::error_code error;
	const auto time = std::filesystem::last_write_time(ToPath(path), error);

	if (error)
	{
		return Error(Format("Can't read the write time of {}", path));
	}

	return static_cast<int64>(time.time_since_epoch().count());
}

int64 GetSecondsSinceWriteTime(int64 write_time)
{
	const std::filesystem::file_time_type time{std::filesystem::file_time_type::duration(write_time)};
	const auto age = std::filesystem::file_time_type::clock::now() - time;

	return static_cast<int64>(std::chrono::duration_cast<std::chrono::seconds>(age).count());
}

Result<> SetWriteTime(StringView path, int64 write_time)
{
	CR_TRY(CheckPath(path));

	std::error_code error;
	const std::filesystem::file_time_type time{std::filesystem::file_time_type::duration(write_time)};
	std::filesystem::last_write_time(ToPath(path), time, error);

	if (error)
	{
		return Error(Format("Can't set the write time of {}", path));
	}

	return {};
}

namespace {

bool WalkFiles(
	StringView root,
	FunctionRef<bool(StringView relative_path)> enters_folder,
	FunctionRef<bool(String&& path, String&& relative_path, const std::filesystem::directory_entry& entry)> visit)
{
	struct PendingFolder
	{
		String Path;
		String RelativePath;
	};

	Array<PendingFolder> pending;
	pending.PushBack(PendingFolder{NormalizeSlashes(root), String()});
	bool complete = true;

	while (!pending.IsEmpty())
	{
		const PendingFolder folder = std::move(pending.Back());
		pending.PopBack();
		const std::filesystem::path folder_path = ToPath(folder.Path.View());

		std::error_code error;
		std::filesystem::directory_iterator iterator(folder_path, error);

		if (error)
		{
			complete = false;

			continue;
		}

		const std::filesystem::directory_iterator end;

		for (; iterator != end; iterator.increment(error))
		{
			std::error_code entry_error;
			String name;

			if (!TryToText(iterator->path().filename(), name))
			{
				complete = false;

				continue;
			}

			const std::filesystem::file_type type = iterator->symlink_status(entry_error).type();

			if (entry_error || IsLinkType(type))
			{
				continue;
			}

			String path = JoinPath(folder.Path.View(), name.View());
			String relative_path = folder.RelativePath.IsEmpty() ? name : JoinPath(folder.RelativePath.View(), name.View());

			if (type == std::filesystem::file_type::directory)
			{
				if (enters_folder(relative_path.View()))
				{
					pending.PushBack(PendingFolder{std::move(path), std::move(relative_path)});
				}

				continue;
			}

			if (type != std::filesystem::file_type::regular)
			{
				continue;
			}

			if (!visit(std::move(path), std::move(relative_path), *iterator))
			{
				complete = false;
			}
		}

		if (error)
		{
			complete = false;
		}
	}

	return complete;
}

} // namespace

Result<> ListFilesWithSuffix(StringView root, StringView suffix, Array<FileEntry>& out_files)
{
	CR_TRY(CheckPath(root));

	const bool complete = WalkFiles(
		root,
		[](StringView) { return true; },
		[&](String&& path, String&&, const std::filesystem::directory_entry& entry) {
			if (!path.View().EndsWith(suffix))
			{
				return true;
			}

			std::error_code error;
			const auto time = entry.last_write_time(error);

			if (error)
			{
				return false;
			}

			out_files.PushBack(FileEntry{std::move(path), static_cast<int64>(time.time_since_epoch().count())});

			return true;
		});

	if (!complete)
	{
		return Error(Format("Could not list all file names under {}", root));
	}

	return {};
}

Result<> ListFolder(StringView path, Array<FolderEntry>& out_entries)
{
	CR_TRY(CheckPath(path));

	std::error_code error;
	std::filesystem::directory_iterator iterator(ToPath(path), error);
	const std::filesystem::directory_iterator end;

	for (; !error && iterator != end; iterator.increment(error))
	{
		FolderEntry entry;

		if (!TryToText(iterator->path().filename(), entry.Name))
		{
			return Error(Format("The name for {} is not valid Unicode", path));
		}

		const std::filesystem::file_type type = iterator->symlink_status(error).type();

		if (error)
		{
			break;
		}

		entry.Kind = IsLinkType(type)                                ? EFolderEntry::Link
		             : type == std::filesystem::file_type::directory ? EFolderEntry::Folder
		                                                             : EFolderEntry::File;
		out_entries.PushBack(std::move(entry));
	}

	if (error)
	{
		return Error(Format("Could not list {}", path));
	}

	return {};
}

Result<> ListFiles(StringView root, Span<const StringView> skipped_folder_names, Array<ListedFile>& out_files)
{
	return ListFilesEntering(
		root,
		[&](StringView relative_path) {
			const StringView name = FileNameOf(relative_path);

			return std::none_of(skipped_folder_names.begin(), skipped_folder_names.end(), [&](StringView skipped_name) {
				return skipped_name == name;
			});
		},
		out_files);
}

Result<> ListFilesEntering(
	StringView root,
	FunctionRef<bool(StringView relative_path)> enters_folder,
	Array<ListedFile>& out_files)
{
	CR_TRY(CheckPath(root));

	const bool complete = WalkFiles(
		root,
		enters_folder,
		[&](String&&, String&& relative_path, const std::filesystem::directory_entry& entry) {
			std::error_code error;
			const auto time = entry.last_write_time(error);

			if (error)
			{
				return false;
			}

			const uintmax_t size = entry.file_size(error);

			if (error)
			{
				return false;
			}

			const int64 write_time = static_cast<int64>(time.time_since_epoch().count());
			out_files.PushBack(ListedFile{std::move(relative_path), static_cast<uint64>(size), write_time});

			return true;
		});

	if (!complete)
	{
		return Error(Format("Could not list the files in {}", root));
	}

	return {};
}

Result<uint64> GetFileSize(StringView path)
{
	CR_TRY(CheckPath(path));

	std::error_code error;
	const uintmax_t size = std::filesystem::file_size(ToPath(path), error);

	if (error)
	{
		return Error(Format("Could not fetch the size of {}", path));
	}

	return static_cast<uint64>(size);
}

Result<> RemoveFolder(StringView path)
{
	CR_TRY(CheckPath(path));

	const std::filesystem::path folder = ToPath(path);
	std::error_code error;

#if defined(_WIN32)
	std::filesystem::recursive_directory_iterator iterator(folder, error);
	const std::filesystem::recursive_directory_iterator end;

	for (; !error && iterator != end; iterator.increment(error))
	{
		std::error_code entry_error;
		const std::filesystem::file_status status = iterator->symlink_status(entry_error);

		if (status.type() != std::filesystem::file_type::directory)
		{
			iterator.disable_recursion_pending();
		}

		const DWORD attributes = GetFileAttributesW(iterator->path().c_str());

		if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0)
		{
			(void)SetFileAttributesW(iterator->path().c_str(), attributes & ~DWORD(FILE_ATTRIBUTE_READONLY));
		}
	}

	error.clear();
#endif

	std::filesystem::remove_all(folder, error);

	if (error)
	{
		return Error(Format("Could not remove the folder {}", path));
	}

	return {};
}

Result<> SetFileReadOnly(StringView path, bool read_only)
{
	CR_TRY(CheckPath(path));

#if defined(_WIN32)
	CR_TRY_ASSIGN(const Array<wchar_t> wide, ToWidePath(path));
	const DWORD attributes = GetFileAttributesW(wide.Data());

	if (attributes == INVALID_FILE_ATTRIBUTES)
	{
		return Error(Format("Can't read the attributes of {}", path));
	}

	const DWORD changed =
		read_only ? (attributes | FILE_ATTRIBUTE_READONLY) : (attributes & ~DWORD(FILE_ATTRIBUTE_READONLY));

	if (changed != attributes && SetFileAttributesW(wide.Data(), changed) == 0)
	{
		return Error(Format("Can't change the read-only state of {}", path));
	}
#else
	const String text(path);
	struct stat status{};

	if (stat(text.CStr(), &status) != 0)
	{
		return Error(Format("Could not read the permissions of {}", path));
	}

	const mode_t mode = status.st_mode & 07777;
	const mode_t changed = read_only ? (mode & ~mode_t(S_IWUSR | S_IWGRP | S_IWOTH)) : (mode | S_IWUSR);

	if (changed != mode && chmod(text.CStr(), changed) != 0)
	{
		return Error(Format("Could not change the read-only state of {}", path));
	}
#endif

	return {};
}

Result<bool> IsFileReadOnly(StringView path)
{
	CR_TRY(CheckPath(path));

#if defined(_WIN32)
	CR_TRY_ASSIGN(const Array<wchar_t> wide, ToWidePath(path));
	const DWORD attributes = GetFileAttributesW(wide.Data());

	if (attributes == INVALID_FILE_ATTRIBUTES)
	{
		return Error(Format("Can't read the attributes of {}", path));
	}

	return (attributes & FILE_ATTRIBUTE_READONLY) != 0;
#else
	const String text(path);
	struct stat status{};

	if (stat(text.CStr(), &status) != 0)
	{
		return Error(Format("Can't read the permissions of {}", path));
	}

	return (status.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0;
#endif
}

Result<> SetFileExecutable(StringView path, bool executable)
{
	CR_TRY(CheckPath(path));

#if defined(_WIN32)
	(void)executable;
	CR_TRY_ASSIGN(const Array<wchar_t> wide, ToWidePath(path));

	if (GetFileAttributesW(wide.Data()) == INVALID_FILE_ATTRIBUTES)
	{
		return Error(Format("Can't find {}", path));
	}
#else
	const String text(path);
	struct stat status{};

	if (stat(text.CStr(), &status) != 0)
	{
		return Error(Format("Could not read the permissions of {}", path));
	}

	const mode_t mode = status.st_mode & 07777;
	const mode_t readable = mode & (S_IRUSR | S_IRGRP | S_IROTH);
	const mode_t changed = executable ? (mode | (readable >> 2)) : (mode & ~mode_t(S_IXUSR | S_IXGRP | S_IXOTH));

	if (changed != mode && chmod(text.CStr(), changed) != 0)
	{
		return Error(Format("Could not change the execution permission of {}", path));
	}
#endif

	return {};
}

namespace {

class OpenedFile
{
public:
	OpenedFile() = default;
	OpenedFile(const OpenedFile&) = delete;
	OpenedFile& operator=(const OpenedFile&) = delete;

	~OpenedFile()
	{
#if defined(_WIN32)
		if (mFile != INVALID_HANDLE_VALUE)
		{
			CloseHandle(mFile);
		}
#else
		if (mFile >= 0)
		{
			close(mFile);
		}
#endif
	}

	bool Open(StringView path)
	{
#if defined(_WIN32)
		const Result<Array<wchar_t>> wide = ToWidePath(path);

		if (!wide)
		{
			return false;
		}

		const DWORD open_error = RetryWhileInUse([&] {
			mFile = CreateFileW(
				wide->Data(),
				GENERIC_READ,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr,
				OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL,
				nullptr);

			return mFile != INVALID_HANDLE_VALUE;
		});

		if (open_error != 0)
		{
			return false;
		}

		LARGE_INTEGER size{};

		if (!GetFileSizeEx(mFile, &size))
		{
			return false;
		}

		mSize = static_cast<uint64>(size.QuadPart);
#else
		const String text(path);
		mFile = open(text.CStr(), O_RDONLY | O_CLOEXEC);

		if (mFile < 0)
		{
			return false;
		}

		struct stat status{};

		if (fstat(mFile, &status) != 0 || S_ISDIR(status.st_mode))
		{
			(void)close(mFile);
			mFile = -1;

			return false;
		}

		const off_t end_position = lseek(mFile, 0, SEEK_END);
		mSize = end_position < 0 ? 0 : static_cast<uint64>(end_position);
#endif

		return true;
	}

	uint64 GetSize() const
	{
		return mSize;
	}

	bool Read(uint64 offset, uint64 size, std::byte* destination) const
	{
		uint64 read_total = 0;

		while (read_total < size)
		{
#if defined(_WIN32)
			OVERLAPPED position{};
			position.Offset = static_cast<DWORD>((offset + read_total) & 0xFFFFFFFFu);
			position.OffsetHigh = static_cast<DWORD>((offset + read_total) >> 32);
			DWORD read = 0;
			const DWORD chunk = static_cast<DWORD>(std::min<uint64>(size - read_total, uint64(1) << 30));

			if (ReadFile(mFile, destination + read_total, chunk, &read, &position) == 0 || read == 0)
			{
				return false;
			}

			read_total += read;
#else
			const ssize_t read = pread(
				mFile,
				destination + read_total,
				static_cast<size_t>(size - read_total),
				static_cast<off_t>(offset + read_total));

			if (read < 0 && errno == EINTR)
			{
				continue;
			}

			if (read <= 0)
			{
				return false;
			}

			read_total += static_cast<uint64>(read);
#endif
		}

		return true;
	}

private:
#if defined(_WIN32)
	HANDLE mFile = INVALID_HANDLE_VALUE;
#else
	int mFile = -1;
#endif
	uint64 mSize = 0;
};

} // namespace

Result<ByteBuffer> ReadFileBytes(StringView path, uint64 offset, uint64 max_size)
{
	CR_TRY(CheckPath(path));

	OpenedFile file;

	if (!file.Open(path))
	{
		return Error(Format("Can't open {}", path));
	}

	const uint64 available = offset >= file.GetSize() ? 0 : file.GetSize() - offset;
	const uint64 wanted = std::min(available, max_size);
	ByteBuffer bytes(static_cast<size_t>(wanted), false);

	if (!file.Read(offset, wanted, bytes.Data()))
	{
		return Error(Format("Can't read {}", path));
	}

	return bytes;
}

Result<> ReadFileHeaderAndBody(
	StringView path,
	void* out_header,
	uint64 header_size,
	ByteBuffer& out_body,
	uint64 max_body_size)
{
	CR_TRY(CheckPath(path));

	OpenedFile file;

	if (!file.Open(path))
	{
		return Error(Format("Can't open {}", path));
	}

	if (file.GetSize() < header_size)
	{
		return Error(Format("{} is shorter than its header", path));
	}

	const uint64 wanted = std::min(file.GetSize() - header_size, max_body_size);
	out_body.SetSize(static_cast<size_t>(wanted), false);

	if (!file.Read(0, header_size, static_cast<std::byte*>(out_header)) ||
	    !file.Read(header_size, wanted, out_body.Data()))
	{
		return Error(Format("Can't read {}", path));
	}

	return {};
}

namespace {

Result<> WriteFileInternal(StringView path, ConstByteView first, ConstByteView second, bool flush)
{
	CR_TRY(CheckPath(path));

#if defined(_WIN32)
	CR_TRY_ASSIGN(const Array<wchar_t> wide, ToWidePath(path));
	HANDLE file = CreateFileW(wide.Data(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		return Error(Format("Can't create {}", path));
	}

	const bool ok = WriteAll(file, first) && WriteAll(file, second) && (!flush || FlushFileBuffers(file) != 0);
	CloseHandle(file);
#else
	const String text(path);
	const int file = open(text.CStr(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (file < 0)
	{
		return Error(Format("Could not create {}", path));
	}

	const bool ok = WriteAll(file, first) && WriteAll(file, second) && (!flush || fsync(file) == 0);
	(void)close(file);
#endif

	if (!ok)
	{
		return Error(Format("Could not write {}", path));
	}

	return {};
}

} // namespace

Result<> WriteFileBytes(StringView path, ConstByteView first, ConstByteView second)
{
	return WriteFileInternal(path, first, second, false);
}

Result<> WriteFileFlushed(StringView path, ConstByteView first, ConstByteView second)
{
	return WriteFileInternal(path, first, second, true);
}

Result<> WriteFileAtomically(StringView path, ConstByteView first, ConstByteView second)
{
	const String temporary_path = Format("{}.{}.tmp", path, UUID().ToString());

	if (Result<> written = WriteFileFlushed(temporary_path.View(), first, second); !written.has_value())
	{
		(void)RemoveFile(temporary_path.View());

		return written;
	}

	if (Result<> replaced = RenameFile(temporary_path.View(), path); !replaced.has_value())
	{
		(void)RemoveFile(temporary_path.View());

		return replaced;
	}

	return {};
}

Result<> WriteTextFileAtomically(StringView path, StringView text)
{
	return WriteFileAtomically(path, Span<const char>(text.Data(), text.Size()).ToByteView());
}

Result<String> GetUserCacheFolder()
{
#if CR_PLATFORM_WINDOWS
	return ReadFolderVariable(L"LOCALAPPDATA");
#else
	const char* home = std::getenv("HOME");

#	if CR_PLATFORM_LINUX
	if (const char* xdg_cache = std::getenv("XDG_CACHE_HOME"); xdg_cache != nullptr && xdg_cache[0] == '/')
	{
		return String(StringView(xdg_cache));
	}
#	endif

	if (home == nullptr || home[0] == '\0')
	{
		return CR_MAKE_ERROR("HOME is not set");
	}

#	if CR_PLATFORM_MACOS
	return JoinPath(StringView(home), "Library/Caches");
#	else
	return JoinPath(StringView(home), ".cache");
#	endif
#endif
}

Result<String> GetUserConfigFolder()
{
#if CR_PLATFORM_WINDOWS
	return ReadFolderVariable(L"APPDATA");
#else
	const char* home = std::getenv("HOME");

#	if CR_PLATFORM_MACOS
	if (home == nullptr || home[0] == '\0')
	{
		return CR_MAKE_ERROR("HOME is not set");
	}

	return JoinPath(StringView(home), "Library/Application Support");
#	else
	const char* xdg_config = std::getenv("XDG_CONFIG_HOME");

	if (xdg_config != nullptr && xdg_config[0] == '/')
	{
		return String(StringView(xdg_config));
	}

	if (home == nullptr || home[0] == '\0')
	{
		return CR_MAKE_ERROR("HOME is not set");
	}

	return JoinPath(StringView(home), ".config");
#	endif
#endif
}

} // namespace CR

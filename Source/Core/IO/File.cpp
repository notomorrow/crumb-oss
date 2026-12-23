// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/File.hpp>

#include <Core/Bits.hpp>
#include <Core/Error.hpp>
#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Core/IO/WidePath.hpp>

#include <algorithm>
#include <cerrno>
#include <string>
#include <system_error>
#include <utility>

#if CR_PLATFORM_WINDOWS
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <fcntl.h>
#	include <io.h>
#	include <windows.h>
#else
#	include <sys/stat.h>
#	include <unistd.h>
#endif

namespace {

using namespace CR;

constexpr uint64 kReadChunkSize = 4 * kKiB;

String ErrnoMessage(int code)
{
	return std::error_code(code, std::generic_category()).message().c_str();
}

int SeekStream(std::FILE* handle, int64 offset, int origin)
{
#if CR_PLATFORM_WINDOWS
	return _fseeki64(handle, offset, origin);
#else
	return fseeko(handle, static_cast<off_t>(offset), origin);
#endif
}

int64 TellStream(std::FILE* handle)
{
#if CR_PLATFORM_WINDOWS
	return _ftelli64(handle);
#else
	return ftello(handle);
#endif
}

#if CR_PLATFORM_WINDOWS

void SetErrnoFromWindowsError(DWORD error)
{
	if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
	{
		errno = ENOENT;
	}
	else
	{
		errno = EACCES;
	}
}
#endif

std::FILE* OpenStream(const String& path, const char* mode)
{
	if (!IsUsablePath(path.View()))
	{
		errno = EINVAL;

		return nullptr;
	}

	const bool is_read = mode[0] == 'r';
	const bool is_binary = mode[1] == 'b';

#if CR_PLATFORM_WINDOWS
	const Result<Array<wchar_t>> wide_path = ToWidePath(path.View());

	if (!wide_path)
	{
		errno = EINVAL;
		return nullptr;
	}

	const HANDLE file = CreateFileW(
		wide_path->Data(),
		is_read ? GENERIC_READ : GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		is_read ? OPEN_EXISTING : CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		SetErrnoFromWindowsError(GetLastError());
		return nullptr;
	}

	const int flags = (is_read ? _O_RDONLY : _O_WRONLY) | (is_binary ? _O_BINARY : _O_TEXT);
	const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(file), flags);

	if (descriptor < 0)
	{
		(void)CloseHandle(file);
		return nullptr;
	}

	std::FILE* handle = _fdopen(descriptor, mode);

	if (handle == nullptr)
	{
		(void)_close(descriptor);
	}

	return handle;
#else
	(void)is_binary;
	std::FILE* handle = std::fopen(path.CStr(), mode);

	if (handle == nullptr || !is_read)
	{
		return handle;
	}

	struct stat status{};

	if (fstat(fileno(handle), &status) == 0 && S_ISDIR(status.st_mode))
	{
		(void)std::fclose(handle);
		errno = EISDIR;

		return nullptr;
	}

	return handle;
#endif
}

uint64 MeasureCurrentSize(std::FILE* handle)
{
#if CR_PLATFORM_WINDOWS
	struct _stat64 status{};

	if (_fstat64(_fileno(handle), &status) != 0 || (status.st_mode & _S_IFREG) == 0)
	{
		return 0;
	}
#else
	struct stat status{};

	if (fstat(fileno(handle), &status) != 0 || !S_ISREG(status.st_mode))
	{
		return 0;
	}
#endif

	return status.st_size > 0 ? static_cast<uint64>(status.st_size) : 0;
}

uint64 MeasureSize(std::FILE* handle)
{
	if (SeekStream(handle, 0, SEEK_END) != 0)
	{
		return 0;
	}

	const int64 end = TellStream(handle);
	(void)SeekStream(handle, 0, SEEK_SET);

	return end > 0 ? static_cast<uint64>(end) : 0;
}

} // namespace

namespace CR {

File::Lock::Lock(File& file) : mpStream(file.mpHandle)
{
	if (mpStream == nullptr)
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	_lock_file(mpStream);
#else
	flockfile(mpStream);
#endif
}

File::Lock::~Lock()
{
	if (mpStream == nullptr)
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	_unlock_file(mpStream);
#else
	funlockfile(mpStream);
#endif
}

File::File(std::FILE* handle, EModType mod_type, EDataType data_type)
	: mpHandle(handle), mModType(mod_type), mDataType(data_type), mbOwned(false)
{
}

File::File(File&& other) noexcept
	: mpHandle(std::exchange(other.mpHandle, nullptr)),
	  mPosition(std::exchange(other.mPosition, 0)),
	  mFilePosition(std::exchange(other.mFilePosition, 0)),
	  mSize(std::exchange(other.mSize, 0)),
	  mModType(other.mModType),
	  mDataType(other.mDataType),
	  mbOwned(other.mbOwned)
{
}

File& File::operator=(File&& other) noexcept
{
	if (this != &other)
	{
		(void)Close();

		mpHandle = std::exchange(other.mpHandle, nullptr);
		mPosition = std::exchange(other.mPosition, 0);
		mFilePosition = std::exchange(other.mFilePosition, 0);
		mSize = std::exchange(other.mSize, 0);
		mModType = other.mModType;
		mDataType = other.mDataType;
		mbOwned = other.mbOwned;
	}

	return *this;
}

File::~File()
{
	(void)Close();
}

File& File::StandardOutput()
{
	static File* sOutput = new File(stdout, EModType::Write, EDataType::Text);

	return *sOutput;
}

File& File::StandardError()
{
	static File* sError = new File(stderr, EModType::Write, EDataType::Text);

	return *sError;
}

Result<> File::Open(StringView path, EModType mod_type, EDataType data_type)
{
	CR_TRY(Close());

	const String path_string(path);
	const bool is_read = mod_type == EModType::Read;
	const bool is_binary = data_type == EDataType::Binary;
	const char* mode = is_read ? (is_binary ? "rb" : "r") : (is_binary ? "wb" : "w");

	std::FILE* handle = OpenStream(path_string, mode);

	if (handle == nullptr)
	{
		return CR_MAKE_ERROR("Cannot open file {}: {}", path_string, ErrnoMessage(errno));
	}

	mpHandle = handle;
	mPosition = 0;
	mFilePosition = 0;
	mSize = 0;
	mModType = mod_type;
	mDataType = data_type;
	mbOwned = true;

	if (is_read)
	{
		mSize = MeasureSize(handle);
	}

	return {};
}

Result<> File::Close()
{
	if (mpHandle == nullptr || !mbOwned)
	{
		return {};
	}

	std::FILE* handle = std::exchange(mpHandle, nullptr);
	mPosition = 0;
	mFilePosition = 0;
	mSize = 0;

	if (std::fclose(handle) != 0)
	{
		return CR_MAKE_ERROR("Cannot close file: {}", ErrnoMessage(errno));
	}

	return {};
}

bool File::IsInteractive() const
{
	if (mpHandle == nullptr)
	{
		return false;
	}

#if CR_PLATFORM_WINDOWS
	const int descriptor = _fileno(mpHandle);
	return descriptor >= 0 && _isatty(descriptor) != 0;
#else
	const int descriptor = fileno(mpHandle);
	return descriptor >= 0 && isatty(descriptor) != 0;
#endif
}

Result<uint64> File::GetFileSize()
{
	if (!IsFileOpen())
	{
		return NotOpen().error();
	}

	return CurrentSize();
}

Result<uint64> File::GetPosition() const
{
	if (!IsFileOpen())
	{
		return NotOpen().error();
	}

	return mPosition;
}

Result<> File::SeekTo(uint64 index)
{
	if (mpHandle == nullptr)
	{
		return NotOpen();
	}

	if (!mbOwned)
	{
		return CR_MAKE_ERROR("A standard stream can't seek");
	}

	mPosition = mModType == EModType::Read ? std::min(index, CurrentSize()) : index;

	return {};
}

Result<> File::SeekBy(uint32 by)
{
	return SeekTo(mPosition + std::min(static_cast<uint64>(by), ~uint64(0) - mPosition));
}

Result<> File::SeekToEnd()
{
	return SeekTo(CurrentSize());
}

Result<String> File::ReadString()
{
	CR_TRY_ASSIGN(const Array<char> chars, Read<char>());

	return String(StringView(chars.Data(), chars.Size()));
}

Result<bool> File::ReadLine(Span<char> out_buffer, StringView& out_line, bool* out_line_ended)
{
	if (!CanRead())
	{
		return CR_MAKE_ERROR("The file can't be read");
	}

	if (out_buffer.Size() < 2)
	{
		return CR_MAKE_ERROR("A line buffer needs room for at least two characters");
	}

	CR_TRY(SyncPosition());

	const size_t limit = out_buffer.Size() - 1;
	size_t length = 0;
	uint64 consumed = 0;
	bool ended = false;

	while (true)
	{
		const int character = std::getc(mpHandle);

		if (character == EOF)
		{
			if (std::ferror(mpHandle) != 0)
			{
				return CR_MAKE_ERROR("Cannot read a line: {}", ErrnoMessage(errno));
			}

			ended = true;
			break;
		}

		++consumed;

		if (character == '\n')
		{
			if (length > 0 && out_buffer[length - 1] == '\r')
			{
				--length;
			}

			ended = true;
			break;
		}

		if (length < limit)
		{
			out_buffer[length++] = static_cast<char>(character);
			continue;
		}

		if (character == '\r')
		{
			const int after = std::getc(mpHandle);

			if (after == '\n')
			{
				++consumed;
				ended = true;
				break;
			}

			out_buffer[length++] = '\r';
			ended = after == EOF;

			if (after != EOF)
			{
				(void)std::ungetc(after, mpHandle);
			}

			break;
		}

		(void)std::ungetc(character, mpHandle);
		--consumed;
		break;
	}

	AdvancePosition(consumed);

	if (out_line_ended != nullptr)
	{
		*out_line_ended = ended;
	}

	if (consumed == 0)
	{
		out_line = StringView();

		return false;
	}

	out_line = StringView(out_buffer.Data(), length);

	return true;
}

Result<uint64> File::ReadRaw(void* data, uint64 size)
{
	if (!CanRead())
	{
		return CR_MAKE_ERROR("The file can't be read");
	}

	if (size == 0)
	{
		return uint64(0);
	}

	CR_TRY(SyncPosition());

	const size_t read = std::fread(data, 1, static_cast<size_t>(size), mpHandle);
	AdvancePosition(read);

	if (read < size && std::ferror(mpHandle) != 0)
	{
		return CR_MAKE_ERROR("Cannot read from the file: {}", ErrnoMessage(errno));
	}

	return static_cast<uint64>(read);
}

Result<> File::WriteRaw(const void* data, uint64 size)
{
	if (!CanWrite())
	{
		return CR_MAKE_ERROR("The file can't be written");
	}

	if (size == 0)
	{
		return {};
	}

	CR_TRY(SyncPosition());

	const size_t written = std::fwrite(data, 1, static_cast<size_t>(size), mpHandle);
	AdvancePosition(written);

	if (written != size)
	{
		return CR_MAKE_ERROR("Cannot write to the file: {}", ErrnoMessage(errno));
	}

	return {};
}

Result<> File::Write(StringView text)
{
	return WriteRaw(text.Data(), text.Size());
}

Result<> File::Write(char character)
{
	return WriteRaw(&character, 1);
}

Result<> File::Flush()
{
	if (mpHandle == nullptr)
	{
		return NotOpen();
	}

	if (std::fflush(mpHandle) != 0)
	{
		return CR_MAKE_ERROR("Cannot flush the file: {}", ErrnoMessage(errno));
	}

	return {};
}

uint64 File::CurrentSize() const
{
	if (mpHandle == nullptr || !mbOwned)
	{
		return mSize;
	}

	if (mModType == EModType::Read)
	{
		return std::max(mSize, MeasureCurrentSize(mpHandle));
	}

	return mSize;
}

Result<ByteBuffer> File::ReadRemainingBytes()
{
	const uint64 size = CurrentSize();
	const uint64 left = size > mPosition ? size - mPosition : 0;
	ByteBuffer bytes(static_cast<size_t>(left), false);

	CR_TRY_ASSIGN(uint64 total, ReadRaw(bytes.Data(), bytes.Size()));

	if (total < bytes.Size())
	{
		bytes.SetSize(static_cast<size_t>(total), false);

		return bytes;
	}

	std::byte chunk[kReadChunkSize];

	while (true)
	{
		CR_TRY_ASSIGN(const uint64 read, ReadRaw(chunk, kReadChunkSize));

		if (read == 0)
		{
			break;
		}

		const size_t new_size = static_cast<size_t>(total + read);

		if (bytes.GetCapacity() < new_size)
		{
			bytes.SetCapacity(new_size + new_size / 2);
		}

		bytes.SetSize(new_size, false);
		Memory::Copy(
			static_cast<void*>(bytes.Data() + total),
			static_cast<const void*>(chunk),
			static_cast<size_t>(read));
		total += read;
	}

	return bytes;
}

Result<> File::SyncPosition()
{
	if (!mbOwned || mPosition == mFilePosition)
	{
		return {};
	}

	if (SeekStream(mpHandle, static_cast<int64>(mPosition), SEEK_SET) != 0)
	{
		return CR_MAKE_ERROR("Cannot seek to {}: {}", mPosition, ErrnoMessage(errno));
	}

	mFilePosition = mPosition;

	return {};
}

void File::AdvancePosition(uint64 count)
{
	if (!mbOwned)
	{
		return;
	}

	if (mDataType == EDataType::Text)
	{
		const int64 position = TellStream(mpHandle);
		mPosition = position >= 0 ? static_cast<uint64>(position) : mPosition + count;
	}
	else
	{
		mPosition += count;
	}

	mFilePosition = mPosition;
	mSize = std::max(mSize, mPosition);
}

Result<> File::NotOpen() const
{
	return CR_MAKE_ERROR("The file is not open");
}

} // namespace CR

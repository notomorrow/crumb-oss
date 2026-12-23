// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Core/IO/FileLock.hpp>

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Format.hpp>
#include <Core/IO/Path.hpp>
#include <Core/IO/WidePath.hpp>

#include <utility>

#if CR_PLATFORM_WINDOWS
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#else
#	include <cerrno>
#	include <fcntl.h>
#	include <sys/file.h>
#	include <unistd.h>
#endif

namespace CR {

FileLock::~FileLock()
{
	Release();
}

FileLock::FileLock(FileLock&& other) noexcept
#if CR_PLATFORM_WINDOWS
	: mpFile(std::exchange(other.mpFile, nullptr))
#else
	: mFile(std::exchange(other.mFile, -1))
#endif
{
}

FileLock& FileLock::operator=(FileLock&& other) noexcept
{
	if (this != &other)
	{
		Release();
#if CR_PLATFORM_WINDOWS
		mpFile = std::exchange(other.mpFile, nullptr);
#else
		mFile = std::exchange(other.mFile, -1);
#endif
	}

	return *this;
}

Result<Optional<FileLock>> FileLock::TryAcquire(StringView path)
{
	if (!IsUsablePath(path))
	{
		return CR_MAKE_ERROR("The path is not valid UTF-8, or has a null character");
	}

	FileLock lock;

#if CR_PLATFORM_WINDOWS
	CR_TRY_ASSIGN(const Array<wchar_t> wide, ToWidePath(path));
	const HANDLE file = CreateFileW(wide.Data(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		const DWORD error = GetLastError();

		if (error == ERROR_SHARING_VIOLATION)
		{
			return Optional<FileLock>();
		}

		return CR_MAKE_ERROR("Can't open the lock file {} (error {})", path, static_cast<uint32>(error));
	}

	lock.mpFile = file;
#else
	const String text(path);
	lock.mFile = open(text.CStr(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);

	if (lock.mFile < 0)
	{
		return CR_MAKE_ERROR("Can't open the lock file {}", path);
	}

	if (flock(lock.mFile, LOCK_EX | LOCK_NB) != 0)
	{
		if (errno == EWOULDBLOCK)
		{
			return Optional<FileLock>();
		}

		return CR_MAKE_ERROR("Can't lock the file {}", path);
	}
#endif

	return Optional<FileLock>(std::move(lock));
}

bool FileLock::IsHeld() const
{
#if CR_PLATFORM_WINDOWS
	return mpFile != nullptr;
#else
	return mFile >= 0;
#endif
}

void FileLock::Release()
{
	if (!IsHeld())
	{
		return;
	}

#if CR_PLATFORM_WINDOWS
	CloseHandle(mpFile);
	mpFile = nullptr;
#else
	(void)close(mFile);
	mFile = -1;
#endif
}

} // namespace CR

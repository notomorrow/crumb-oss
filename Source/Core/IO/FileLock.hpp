// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

namespace CR {

class FileLock
{
public:
	FileLock() = default;
	~FileLock();

	FileLock(const FileLock&) = delete;
	FileLock& operator=(const FileLock&) = delete;

	FileLock(FileLock&& other) noexcept;
	FileLock& operator=(FileLock&& other) noexcept;

	static Result<Optional<FileLock>> TryAcquire(StringView path);

	bool IsHeld() const;

	void Release();

private:
#if CR_PLATFORM_WINDOWS
	void* mpFile = nullptr;
#else
	int32 mFile = -1;
#endif
};

} // namespace CR

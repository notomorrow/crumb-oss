// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Threads/ThreadId.hpp>

namespace CR {



class ScopedThreadId
{
public:
	explicit ScopedThreadId(const ThreadId& id) : mPrevious(CurrentThreadId())
	{
		SetCurrentThreadId(id);
	}

	~ScopedThreadId()
	{
		SetCurrentThreadId(mPrevious);
	}

	ScopedThreadId(const ScopedThreadId&) = delete;
	ScopedThreadId& operator=(const ScopedThreadId&) = delete;

private:
	ThreadId mPrevious;
};

} // namespace CR

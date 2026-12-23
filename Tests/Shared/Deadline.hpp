// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <chrono>

namespace CR {

class Deadline
{
public:
	explicit Deadline(std::chrono::seconds limit) : mEnd(std::chrono::steady_clock::now() + limit) {}

	bool Passed() const
	{
		return std::chrono::steady_clock::now() >= mEnd;
	}

private:
	std::chrono::steady_clock::time_point mEnd;
};

} // namespace CR

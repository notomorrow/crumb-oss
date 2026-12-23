// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Types.hpp>

#include <chrono>

namespace CR {

inline uint64 NowMilliseconds()
{
	const auto since_epoch = std::chrono::system_clock::now().time_since_epoch();

	return static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(since_epoch).count());
}

inline uint64 NowMonotonicMilliseconds()
{
	const auto since_start = std::chrono::steady_clock::now().time_since_epoch();

	return static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(since_start).count());
}

} // namespace CR

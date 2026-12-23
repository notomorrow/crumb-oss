// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Format.hpp>

#include <doctest/doctest.h>

#include <atomic>

namespace CR {


inline constexpr const char* kTestSkippedMarker = "[CR_TEST_SKIPPED]";


inline constexpr int kTestSkippedReturnCode = 77;


inline std::atomic<bool> gTestSkipped = false;


inline void ReportSkipped(StringView reason)
{
	gTestSkipped.store(true, std::memory_order_relaxed);
	MESSAGE(doctest::String(Format("{} {}", kTestSkippedMarker, reason).CStr()));
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

#if defined(_WIN32)

namespace CR {

Result<Array<wchar_t>> Utf8ToWide(StringView text);

Result<String> WideToUtf8(Span<const wchar_t> text);

Result<Array<wchar_t>> ToWidePath(StringView path);

} // namespace CR

#endif

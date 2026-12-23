// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

bool ReadUtf8CodePoint(StringView text, size_t& index, uint32& out_code_point);
bool AppendUtf8CodePoint(uint32 code_point, String& out_text);

bool IsValidUtf8(StringView text);
bool HasNullCharacter(StringView text);
StringView TruncateUtf8(StringView text, size_t max_bytes);

} // namespace CR

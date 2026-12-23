// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

enum class ELineEndings : uint8
{
	LF,
	CRLF,
	Native,
};

ELineEndings ResolveLineEndings(ELineEndings line_endings);
StringView GetLineEndingText(ELineEndings line_endings);
bool HasCrLf(StringView text);

String NormalizeLineEndings(StringView text);
void NormalizeLineEndingsInPlace(String& text);

String ConvertLineEndings(StringView text, ELineEndings line_endings);

} // namespace CR

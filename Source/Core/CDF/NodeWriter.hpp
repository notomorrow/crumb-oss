// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/CDF/CDFNode.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Types.hpp>

namespace CR {

bool IsValidCDFIdentifier(StringView text);

void WriteCDFNode(const CDFNode& node, int32 indent, String& out_text);

String FormatCDFFloat(float32 value);
String FormatCDFFloat(float64 value);

} // namespace CR

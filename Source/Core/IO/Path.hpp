// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

namespace CR {

String JoinPath(StringView folder, StringView relative);
String NormalizeSlashes(StringView path);

StringView FolderOf(StringView path);
StringView FileNameOf(StringView path);
StringView StemOf(StringView path);

bool IsAbsolutePath(StringView path);

String ReplacePathExtension(StringView path, StringView extension);
String ResolveRelativeToFile(StringView including_file, StringView path);

String CollapseDotSegments(StringView path);

bool IsPathInsideFolder(StringView path, StringView folder);
bool IsUsablePath(StringView path);

Result<String> NormalizeRelativePath(StringView path);
StringView TrimSlashes(StringView path);

String MakePathKey(StringView path);
String MakeSafeFileName(StringView name, StringView fallback);

} // namespace CR

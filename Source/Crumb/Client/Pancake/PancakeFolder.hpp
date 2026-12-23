// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>

namespace CR::PancakeDetail {

struct PancakeFolderContent
{
	Array<String> Files;
	Array<String> EmptyFolders;
};

Result<PancakeFolderContent> ListPancakeFolder(StringView folder);

} // namespace CR::PancakeDetail

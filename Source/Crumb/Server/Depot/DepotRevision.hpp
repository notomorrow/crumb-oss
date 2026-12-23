// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/String.hpp>
#include <Core/Function.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

struct DepotRevision
{
	FileId File = {};
	String Path;
	ChangeId Change = {};
	uint32 Number = 0;
	EFileAction Action = EFileAction::Add;
	FileType Type;
	ContentHash Content;
	uint64 Size = 0;
	String SourcePath;
};

using DepotRevisionCallback = FunctionRef<Result<>(const DepotRevision& revision)>;

} // namespace CR

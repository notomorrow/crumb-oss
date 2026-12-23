// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

class Workspace;

struct PlacedFile
{
	uint64 Size = 0;
	int64 WriteTime = 0;
};

Result<PlacedFile> PlaceFile(
	const Workspace& workspace,
	StringView temp_path,
	StringView stream_path,
	const FileType& type,
	Optional<int64> write_time = {});

Result<bool> RemoveWorkspaceFile(const Workspace& workspace, StringView stream_path);
Result<bool> MoveWorkspaceFile(const Workspace& workspace, StringView from_stream_path, StringView to_stream_path);

Result<> MakeWritable(const Workspace& workspace, StringView stream_path);
Result<> MakeReadOnly(const Workspace& workspace, StringView stream_path, const FileType& type);

} // namespace CR

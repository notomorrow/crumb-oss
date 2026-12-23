// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

struct DepotSubmitFile
{
	String Path;
	EFileAction Action = EFileAction::Add;
	ChangeId BaseChange = {};
	FileType Type;
	ContentHash Content;
	uint64 Size = 0;
	String MoveSource;
	Array<ContentChunk> Chunks;
};

struct DepotSubmitPlan
{
	WorkspaceId Workspace = {};
	UserId User = {};
	UUID SubmitKey = UUID::Invalid();
	PendingChangeId Change = {};
	String Description;
	Span<const DepotSubmitFile> Files;
};

struct DepotBeginResult
{
	ChangeId Submitted = {};
	StreamId Stream = {};
	Array<ContentHash> MissingChunks;
};

struct DepotCommitResult
{
	ChangeId Change = {};
	uint64 Time = 0;
	bool bAlreadyCommitted = false;
};

} // namespace CR

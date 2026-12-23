// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Function.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileAction.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Common/Protocol/ShelfMessages.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>
#include <Crumb/Server/Depot/DepotOpenedFile.hpp>
#include <Crumb/Server/Depot/DepotSubmitRequest.hpp>

namespace CR {

using DepotShelfPathCheck = FunctionRef<DepotResult<>(StringView stream_root, StringView stream_path)>;

struct DepotShelf
{
	PendingChangeId Change = {};

	WorkspaceId Workspace = {};
	String WorkspaceName;

	StreamId Stream = {};
	String StreamRoot;

	UserId Owner = {};
	String OwnerName;

	uint64 Time = 0;
	uint32 FileCount = 0;
	uint64 TotalBytes = 0;

	String Description;
};

struct DepotShelvedFile
{
	String Path;
	EFileAction Action = EFileAction::Add;
	ChangeId BaseChange = {};

	FileType Type;
	ContentHash Content;
	uint64 Size = 0;

	String MoveSource;
	String MoveTarget;
};

struct DepotShelvePlan
{
	WorkspaceId Workspace = {};
	UserId User = {};

	PendingChangeId Change = {};
	Span<const DepotSubmitFile> Files;
};

struct DepotShelvePrepareResult
{
	StreamId Stream = {};

	Array<ContentHash> MissingChunks;
	Array<ChunkedContent> UnverifiedContents;
};

struct DepotShelveResult
{
	bool bStored = false;
	PendingChangeId Change = {};

	uint64 Time = 0;
	uint32 FileCount = 0;
	uint64 TotalBytes = 0;

	Array<ContentHash> MissingChunks;
};

struct DepotDeleteShelfResult
{
	bool bDeleted = false;

	uint32 FilesRemoved = 0;
	uint32 FilesRemaining = 0;
};

struct DepotUnshelveEntry
{
	String Path;
	ChangeId HaveChange = {};
};

struct DepotUnshelveFile
{
	DepotOpenedFile Opened;
	EUnshelveOutcome Outcome = EUnshelveOutcome::Opened;
	ChangeId TargetBase = {};
	ContentHash Content;
	uint64 Size = 0;
	Array<ChangeId> ChangesBetween;
	String RefusalDetail;
};

} // namespace CR

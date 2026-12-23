// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Core/Utilities/UUID.hpp>
#include <Crumb/Common/Depot/DepotIds.hpp>
#include <Crumb/Common/Depot/FileType.hpp>
#include <Crumb/Server/Depot/DepotStream.hpp>

namespace CR {

class Depot;

inline constexpr uint64 kDefaultOldShelfSeconds = 7ull * 24 * 60 * 60;

inline constexpr uint64 kDefaultLongLockSeconds = 24ull * 60 * 60;

struct ServerReportOptions
{
	uint64 OldShelfSeconds = kDefaultOldShelfSeconds;
	uint64 LongLockSeconds = kDefaultLongLockSeconds;
	Optional<uint64> Now;
};

struct StreamSizeReport
{
	String StreamRoot;
	EStreamState State = EStreamState::Open;
	uint64 LiveFiles = 0;
	uint64 HeadBytes = 0;
	uint64 TotalRevisions = 0;
	uint64 PrunedRevisions = 0;
	uint64 RevisionBytes = 0;
	uint64 UniqueContents = 0;
	uint64 UniqueBytes = 0;
};

struct TypeSizeReport
{
	FileType Type;
	uint64 LiveFiles = 0;
	uint64 HeadBytes = 0;
	uint64 TotalRevisions = 0;
	uint64 RevisionBytes = 0;
};

struct OldShelfReport
{
	PendingChangeId Change = {};
	String StreamRoot;
	String OwnerName;
	String WorkspaceName;
	String Description;
	uint64 Time = 0;
	uint64 AgeSeconds = 0;
	uint64 NumFiles = 0;
	uint64 TotalBytes = 0;
};

struct LongLockReport
{
	String DepotPath;
	String WorkspaceName;
	String UserName;
	uint64 Time = 0;
	uint64 AgeSeconds = 0;
};

struct ServerReport
{
	UUID ServerId = UUID::Invalid();
	uint64 GeneratedTime = 0;
	ChangeId LatestChange = {};
	uint64 NumDepots = 0;
	uint64 NumStreams = 0;
	uint64 NumUsers = 0;
	uint64 NumActiveUsers = 0;
	uint64 NumWorkspaces = 0;
	uint64 TotalContents = 0;
	uint64 TotalContentBytes = 0;
	uint64 TotalChunks = 0;
	uint64 UncompressedChunkBytes = 0;
	uint64 StoredChunkBytes = 0;
	uint64 StagedChunks = 0;
	uint64 StagedChunkBytes = 0;
	uint64 TotalShelves = 0;
	uint64 TotalLocks = 0;
	Array<StreamSizeReport> Streams;
	Array<TypeSizeReport> Types;
	Array<OldShelfReport> OldShelves;
	Array<LongLockReport> LongLocks;
};

Result<ServerReport> GenerateServerReport(Depot& depot, const ServerReportOptions& options = {});

Result<ServerReport> GenerateServerReport(StringView root, const ServerReportOptions& options = {});

} // namespace CR

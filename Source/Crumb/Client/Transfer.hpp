// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Containers/String.hpp>
#include <Core/Function.hpp>
#include <Core/Types.hpp>
#include <Crumb/Client/ClientResult.hpp>
#include <Crumb/Client/Workspace/PlaceFile.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Common/Depot/FileType.hpp>

namespace CR {

class ChunkCache;
class Connection;
class TaskSystem;
class Workspace;

inline constexpr uint64 kTransferUnitBytes = 8 * kMiB;

struct TransferOptions
{
	uint32 MaxConnections = 8;
	TaskSystem* pTasks = nullptr;
};

struct UploadSource
{
	String LocalPath;
	FileType Type;
	Array<ContentChunk> Chunks;
};

struct UploadStats
{
	uint64 ChunksSent = 0;
	uint64 ChunksStored = 0;
	uint64 RawBytes = 0;
	uint64 WireBytes = 0;
	uint64 Requests = 0;
	uint32 Connections = 0;
};

ClientResult<UploadStats> UploadChunks(
	Connection& connection,
	Span<const UploadSource> sources,
	Span<const ContentHash> missing,
	const TransferOptions& options = {});

ClientResult<UploadStats> UploadMissingChunks(
	Connection& connection,
	Span<const UploadSource> sources,
	const TransferOptions& options = {});

struct DownloadFile
{
	String StreamPath;
	ContentHash ContentId;
	uint64 Size = 0;
	FileType Type;
};

struct DownloadStats
{
	uint64 FilesPlaced = 0;
	uint64 ChunksFromCache = 0;
	uint64 ChunksFetched = 0;
	uint64 RawBytes = 0;
	uint64 WireBytes = 0;
	uint64 Requests = 0;
	uint32 Connections = 0;
};

using PlacedFileCallback = FunctionRef<Result<>(size_t index, const PlacedFile& placed)>;

ClientResult<DownloadStats> DownloadFiles(
	Workspace& workspace,
	Connection& connection,
	ChunkCache* cache,
	Span<const DownloadFile> files,
	PlacedFileCallback on_placed,
	const TransferOptions& options = {});

using ContentSink = FunctionRef<Result<>(ConstByteView bytes)>;

ClientResult<DownloadStats> ReadContent(
	Connection& connection,
	ChunkCache* cache,
	const ContentHash& content_id,
	uint64 size,
	ContentSink sink);

} // namespace CR

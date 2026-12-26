// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Database/Database.hpp>
#include <Crumb/Common/Database/Statement.hpp>
#include <Crumb/Server/Depot/DepotError.hpp>

namespace CR::DepotDetail {

struct ChunkedContentView
{
	ContentHash Id;
	uint64 Size = 0;
	Span<const ContentChunk> Chunks;
};

DepotResult<> ValidateChunkedContent(const ChunkedContentView& content);
DepotResult<> ValidateChunkedContent(const ChunkedContent& content);

DepotResult<> InsertContents(Database& writer, Span<const ChunkedContentView> contents);

struct ContentRow
{
	uint64 Size = 0;
	uint64 NumChunks = 0;
	bool bVerified = false;
};

class ContentStatements
{
public:
	static DepotResult<ContentStatements> Prepare(Database& database);

	DepotResult<Optional<ContentRow>> Find(const ContentHash& id);

	DepotResult<bool> HasEveryChunk(const ContentHash& id);

	DepotResult<> ReadChunkList(const ContentHash& id, ChunkedContent& out_content);

private:
	Statement mFindContent;
	Statement mCountMissing;
	Statement mHasChunk;
	Statement mReadChunks;
};

class ChunkStagingStatements
{
public:
	static DepotResult<ChunkStagingStatements> Prepare(Database& writer);

	DepotResult<> Touch(const ContentHash& id, uint64 time);

	DepotResult<> MakePermanent(const ContentHash& id);

private:
	Statement mTouch;
	Statement mMakePermanent;
};

} // namespace CR::DepotDetail

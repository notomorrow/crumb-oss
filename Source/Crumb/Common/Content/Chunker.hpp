// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Function.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ChunkCutter.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

namespace CR {

using ChunkCallback = FunctionRef<Result<>(const ContentChunk& chunk, ConstByteView bytes)>;

class Chunker
{
public:
	explicit Chunker(const ChunkerSettings& settings = {});

	Result<> Update(ConstByteView bytes, ChunkCallback on_chunk = nullptr);

	Result<ChunkedContent> Finish(ChunkCallback on_chunk = nullptr);

private:
	Result<> EmitChunk(ConstByteView bytes, ChunkCallback on_chunk);
	Result<> EmitChunkWithHash(ConstByteView bytes, const ContentHash& hash, ChunkCallback on_chunk);

	ChunkCutter mCutter;
	ContentHasher mContentHasher;
	ByteBuffer mPending;
	ChunkedContent mContent;
};

Result<ChunkedContent> ChunkBytes(
	ConstByteView bytes,
	const ChunkerSettings& settings = {},
	ChunkCallback on_chunk = nullptr);

} // namespace CR

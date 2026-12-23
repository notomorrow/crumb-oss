// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Function.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>
#include <Crumb/Server/Store/ChunkStore.hpp>

namespace CR {

struct DepotChunk
{
	ContentHash Hash;
	uint32 Size = 0;
	uint64 StoredSize = 0;
	EChunkCodec Codec = EChunkCodec::None;
	EChunkLocation Location = EChunkLocation::Small;
};

using DepotChunkListCallback = FunctionRef<Result<>(const ChunkedContent& content)>;

} // namespace CR

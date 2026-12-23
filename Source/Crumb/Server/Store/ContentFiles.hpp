// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>

namespace CR {

class ChunkStore;
class TaskSystem;

inline constexpr uint64 kContentBatchBytes = 16 * kMiB;

struct StoreContentStats
{
	uint64 NumChunks = 0;
	uint64 NumChunksWritten = 0;
	uint64 ChunkBytesWritten = 0;
	uint64 StoredBytesWritten = 0;
};

Result<ChunkedContent> StoreContent(
	ChunkStore& store,
	StringView path,
	TaskSystem* tasks = nullptr,
	StoreContentStats* out_stats = nullptr,
	const ChunkerSettings& settings = {});

Result<> LoadContent(ChunkStore& store, const ChunkedContent& content, StringView path, TaskSystem* tasks = nullptr);

} // namespace CR

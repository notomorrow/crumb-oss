// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/Chunker.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>

namespace CR {

class TaskSystem;

inline constexpr uint64 kChunkFileWindowSize = 64 * kMiB;

Result<ChunkedContent> ChunkFile(
	StringView path,
	const ChunkerSettings& settings = {},
	TaskSystem* tasks = nullptr,
	ChunkCallback on_chunk = nullptr);

} // namespace CR

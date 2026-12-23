// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentChunk.hpp>

#include <atomic>

namespace CR {

class ChunkStore;
class TaskSystem;

enum class EStoredContentCheck : uint8
{
	Matches,
	Mismatch,
	MissingChunk,
};

inline constexpr uint64 kStoredContentBatchBytes = 8 * 1024 * 1024;

Result<EStoredContentCheck> CheckStoredContent(
	ChunkStore& store,
	const ChunkedContent& content,
	TaskSystem* tasks,
	const std::atomic<bool>* stopping);

} // namespace CR

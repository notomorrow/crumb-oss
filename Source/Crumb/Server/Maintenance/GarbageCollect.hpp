// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

namespace CR {

class ChunkStore;
class Depot;

inline constexpr uint64 kDefaultGcStagedGraceSeconds = 7ull * 24 * 60 * 60;

struct GarbageCollectOptions
{
	bool bPreview = false;
	uint64 StagedGraceSeconds = kDefaultGcStagedGraceSeconds;
	Optional<uint64> Now;
};

struct GarbageCollectStats
{
	bool bPreview = false;
	uint64 PrunedRevisions = 0;
	uint64 RemovedStalePlans = 0;
	uint64 RemovedContents = 0;
	uint64 RemovedChunks = 0;
	uint64 ReclaimedBytes = 0;
	uint64 RemovedTempFiles = 0;
	uint64 RemovedExpiredTokens = 0;
	uint64 LiveContents = 0;
	uint64 LiveChunks = 0;
};

Result<GarbageCollectStats> RunGarbageCollection(
	Depot& depot,
	ChunkStore& store,
	const GarbageCollectOptions& options = {});

Result<GarbageCollectStats> RunGarbageCollection(StringView root, const GarbageCollectOptions& options = {});

} // namespace CR

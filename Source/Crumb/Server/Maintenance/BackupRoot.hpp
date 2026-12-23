// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/StringView.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {

class ChunkStore;
class Depot;

struct BackupStats
{
	uint64 MetaDatabaseBytes = 0;
	uint64 SmallDatabaseBytes = 0;
	uint64 CopiedLooseChunks = 0;
	uint64 SkippedLooseChunks = 0;
	uint64 CopiedLooseBytes = 0;
};

Result<BackupStats> BackupServerRoot(Depot& depot, ChunkStore& store, StringView destination);

Result<BackupStats> BackupServerRoot(StringView root, StringView destination);

} // namespace CR

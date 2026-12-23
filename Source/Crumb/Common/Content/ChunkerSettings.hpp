// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>

namespace CR {









struct ChunkerSettings
{
	
	
	static constexpr uint32 kMaxChunkSizeLimit = 7 * kMiB;

	uint32 MinSize = 256 * kKiB;
	uint32 AverageSize = 1 * kMiB;
	uint32 MaxSize = 4 * kMiB;
	uint32 NormalizationLevel = 2;
	uint64 GearSeed = 0x6372756D62636463ull;

	bool operator==(const ChunkerSettings& other) const = default;

	
	Result<> Validate() const;
};


struct GearTable
{
	uint64 Values[256] = {};

	
	static GearTable FromSeed(uint64 seed);
};

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/ChunkerSettings.hpp>

#include <Core/Format.hpp>

#include <bit>

namespace CR {

namespace {

uint64 NextSplitMix64(uint64& state)
{
	state += 0x9E3779B97F4A7C15ull;
	uint64 value = state;
	value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
	value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;

	return value ^ (value >> 31);
}

} // namespace

Result<> ChunkerSettings::Validate() const
{
	if (MinSize < 64 || MinSize >= AverageSize || AverageSize >= MaxSize)
	{
		return CR_MAKE_ERROR(
			"Chunk sizes must rise from at least 64 bytes, but are {}, {} and {}",
			MinSize,
			AverageSize,
			MaxSize);
	}

	if (MaxSize > kMaxChunkSizeLimit)
	{
		return CR_MAKE_ERROR("The largest chunk, {} bytes, is past the limit of {}", MaxSize, kMaxChunkSizeLimit);
	}

	if (!std::has_single_bit(AverageSize))
	{
		return CR_MAKE_ERROR("The average chunk size, {} bytes, is not a power of two", AverageSize);
	}

	const uint32 average_bits = static_cast<uint32>(std::countr_zero(AverageSize));

	if (NormalizationLevel >= average_bits || average_bits + NormalizationLevel > 63)
	{
		return CR_MAKE_ERROR(
			"A normalization level of {} doesn't fit an average chunk size of {} bytes",
			NormalizationLevel,
			AverageSize);
	}

	return {};
}

GearTable GearTable::FromSeed(uint64 seed)
{
	GearTable table;
	uint64 state = seed;

	for (uint64& value : table.Values)
	{
		value = NextSplitMix64(state);
	}

	return table;
}

} // namespace CR

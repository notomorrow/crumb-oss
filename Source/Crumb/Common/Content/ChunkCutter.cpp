// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/ChunkCutter.hpp>

#include <Core/Assert.hpp>

#include <algorithm>
#include <bit>

namespace CR {

namespace {

uint64 MakeTopMask(uint32 bits)
{
	return ~0ull << (64 - bits);
}

} // namespace

ChunkCutter::ChunkCutter(const ChunkerSettings& settings)
	: mSettings(settings), mGear(GearTable::FromSeed(settings.GearSeed))
{
	CR_ASSERT(settings.Validate().has_value(), "A chunk cutter was given settings that don't validate");

	const uint32 average_bits = static_cast<uint32>(std::countr_zero(settings.AverageSize));
	mMaskSmall = MakeTopMask(average_bits + settings.NormalizationLevel);
	mMaskLarge = MakeTopMask(average_bits - settings.NormalizationLevel);
}

Optional<size_t> ChunkCutter::FindCut(ConstByteView bytes)
{
	const uint8* data = reinterpret_cast<const uint8*>(bytes.Data());
	const size_t size = bytes.Size();
	size_t index = 0;

	if (mChunkSize < mSettings.MinSize)
	{
		const size_t skipped = static_cast<size_t>(std::min<uint64>(mSettings.MinSize - mChunkSize, size));
		index += skipped;
		mChunkSize += skipped;
	}

	while (index < size)
	{
		const bool before_average = mChunkSize < mSettings.AverageSize;
		const uint64 mask = before_average ? mMaskSmall : mMaskLarge;
		const uint64 stage_end = before_average ? mSettings.AverageSize : mSettings.MaxSize;
		const size_t end = static_cast<size_t>(std::min<uint64>(size, index + (stage_end - mChunkSize)));
		const size_t start = index;
		uint64 hash = mHash;

		for (; index < end; ++index)
		{
			hash = (hash << 1) + mGear.Values[data[index]];

			if ((hash & mask) == 0)
			{
				Reset();

				return index + 1;
			}
		}

		mHash = hash;
		mChunkSize += end - start;

		if (mChunkSize == mSettings.MaxSize)
		{
			Reset();

			return index;
		}
	}

	return {};
}

void ChunkCutter::Reset()
{
	mHash = 0;
	mChunkSize = 0;
}

} // namespace CR

// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>

namespace CR {

class ChunkCutter
{
public:
	explicit ChunkCutter(const ChunkerSettings& settings = {});

	Optional<size_t> FindCut(ConstByteView bytes);

	void Reset();

	uint64 GetChunkSize() const
	{
		return mChunkSize;
	}

	const ChunkerSettings& GetSettings() const
	{
		return mSettings;
	}

private:
	ChunkerSettings mSettings;
	GearTable mGear;
	uint64 mMaskSmall = 0;
	uint64 mMaskLarge = 0;
	uint64 mHash = 0;
	uint64 mChunkSize = 0;
};

} // namespace CR

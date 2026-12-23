// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Array.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>

namespace CR {





struct ContentChunk
{
	ContentHash Hash;
	uint64 Offset = 0;
	uint32 Size = 0;

	bool operator==(const ContentChunk& other) const = default;
};






struct ChunkedContent
{
	ContentHash Id;
	uint64 Size = 0;
	Array<ContentChunk> Chunks;
};

} // namespace CR

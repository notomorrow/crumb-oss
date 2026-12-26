// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Bits.hpp>
#include <Core/Containers/Span.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>

#include <cstddef>

namespace CR {

constexpr uint64 GetZstdMaxDecodedSize(uint64 compressed_size)
{
	return (compressed_size / 4 + 1) * (128 * kKiB);
}

Result<uint64> GetZstdFrameContentSize(ConstByteView compressed);

Result<ByteBuffer> CompressZstd(ConstByteView bytes, int32 level);

Result<Optional<ByteBuffer>> TryCompressZstd(ConstByteView bytes, int32 level, size_t max_output_size);

Result<size_t> DecompressZstd(ConstByteView compressed, ByteView out_bytes);

} // namespace CR

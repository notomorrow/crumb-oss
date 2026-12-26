// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Crumb/Common/Content/ContentHash.hpp>

namespace CR {

enum class EChunkCodec : uint8
{
	None,
	Zstd,
};

inline constexpr int32 kChunkZstdLevel = 3;

struct EncodedChunk
{
	EChunkCodec Codec = EChunkCodec::None;
	ByteBuffer Bytes;
};

Result<EncodedChunk> EncodeChunk(ConstByteView bytes);

Result<ByteBuffer> DecodeChunk(EChunkCodec codec, ConstByteView encoded, uint32 size, const ContentHash& hash);

Result<ByteBuffer> DecodeChunkUnchecked(EChunkCodec codec, ConstByteView encoded, uint32 size);

Result<> VerifyChunk(EChunkCodec codec, ConstByteView encoded, uint32 size, const ContentHash& hash);

} // namespace CR

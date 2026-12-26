// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#pragma once

#include <Core/Containers/Span.hpp>
#include <Core/Containers/StringView.hpp>
#include <Core/Memory/ByteBuffer.hpp>
#include <Core/Result.hpp>
#include <Core/Types.hpp>
#include <Core/Utilities/Optional.hpp>
#include <Crumb/Common/Content/ChunkCodec.hpp>

namespace CR {

struct LooseChunkHeader
{
	static constexpr size_t kSize = 16;

	static constexpr uint8 kFormatVersion = 1;

	EChunkCodec Codec = EChunkCodec::None;
	uint32 Size = 0;
	uint32 EncodedSize = 0;

	void Write(uint8 (&out_bytes)[kSize]) const;

	static Result<LooseChunkHeader> Read(const uint8 (&bytes)[kSize]);
};

struct LooseChunkContents
{
	LooseChunkHeader Header;
	ByteBuffer Payload;
};

Result<> WriteLooseChunkFile(StringView path, EChunkCodec codec, uint32 size, ConstByteView encoded);

Result<LooseChunkContents> ReadLooseChunkFile(StringView path, uint32 max_encoded_size);

Result<Optional<LooseChunkContents>> TryReadLooseChunkFile(StringView path, uint32 max_encoded_size);

} // namespace CR

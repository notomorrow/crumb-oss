// ----------------------------------------
// Copyright (c) 2026 No Tomorrow Games.
// SPDX-License-Identifier: BSD-3-Clause
// ----------------------------------------

#include <Crumb/Common/Content/ChunkCodec.hpp>

#include <Core/Format.hpp>
#include <Core/IO/Zstd.hpp>
#include <Crumb/Common/Content/ChunkerSettings.hpp>
#include <Crumb/Common/Content/ContentHasher.hpp>

namespace CR {

namespace {

size_t MaxSavedSize(size_t size)
{
	return static_cast<size_t>((static_cast<uint64>(size) * 19) / 20);
}

Result<> CheckRawSize(ConstByteView encoded, uint32 size)
{
	if (encoded.Size() != size)
	{
		return CR_MAKE_ERROR("A raw chunk holds {} bytes where {} were expected", encoded.Size(), size);
	}

	return {};
}

Result<> CheckHash(ConstByteView decoded, const ContentHash& hash)
{
	const ContentHash decoded_hash = HashContent(decoded);

	if (decoded_hash != hash)
	{
		return CR_MAKE_ERROR("A chunk decoded to bytes hashing to {} where {} was expected", decoded_hash, hash);
	}

	return {};
}

Result<ByteBuffer> DecodeBytes(EChunkCodec codec, ConstByteView encoded, uint32 size)
{
	switch (codec)
	{
	case EChunkCodec::None:
	{
		CR_TRY(CheckRawSize(encoded, size));

		return ByteBuffer(encoded);
	}
	case EChunkCodec::Zstd:
	{
		if (encoded.IsEmpty() || size == 0)
		{
			return CR_MAKE_ERROR("A zstd chunk of {} bytes claims {} bytes, but an empty chunk is always raw", encoded.Size(), size);
		}

		if (size > ChunkerSettings::kMaxChunkSizeLimit)
		{
			return CR_MAKE_ERROR(
				"A zstd chunk claims {} bytes, more than the {} a chunk may hold",
				size,
				ChunkerSettings::kMaxChunkSizeLimit);
		}

		if (GetZstdMaxDecodedSize(encoded.Size()) < size)
		{
			return CR_MAKE_ERROR("A zstd chunk of {} bytes can't decode to {} bytes", encoded.Size(), size);
		}

		CR_TRY_ASSIGN(const uint64 frame_size, GetZstdFrameContentSize(encoded));

		if (frame_size != size)
		{
			return CR_MAKE_ERROR("A zstd chunk header says {} bytes where {} were expected", frame_size, size);
		}

		ByteBuffer decoded(size, false);
		CR_TRY_ASSIGN(const size_t decoded_size, DecompressZstd(encoded, decoded.ToByteView()));

		if (decoded_size != size)
		{
			return CR_MAKE_ERROR("A zstd chunk decoded to {} bytes where {} were expected", decoded_size, size);
		}

		return decoded;
	}
	}

	return CR_MAKE_ERROR("A chunk has an unknown codec, {}", static_cast<uint32>(codec));
}

} // namespace

Result<EncodedChunk> EncodeChunk(ConstByteView bytes)
{
	EncodedChunk encoded;

	if (bytes.Size() != 0)
	{
		CR_TRY_ASSIGN(
			Optional<ByteBuffer> compressed,
			TryCompressZstd(bytes, kChunkZstdLevel, MaxSavedSize(bytes.Size())));

		if (compressed.HasValue())
		{
			encoded.Codec = EChunkCodec::Zstd;
			encoded.Bytes = std::move(*compressed);

			return encoded;
		}
	}

	encoded.Bytes = ByteBuffer(bytes);

	return encoded;
}

Result<ByteBuffer> DecodeChunk(EChunkCodec codec, ConstByteView encoded, uint32 size, const ContentHash& hash)
{
	CR_TRY_ASSIGN(ByteBuffer decoded, DecodeBytes(codec, encoded, size));
	CR_TRY(CheckHash(decoded.ToByteView(), hash));

	return decoded;
}

Result<ByteBuffer> DecodeChunkUnchecked(EChunkCodec codec, ConstByteView encoded, uint32 size)
{
	return DecodeBytes(codec, encoded, size);
}

Result<> VerifyChunk(EChunkCodec codec, ConstByteView encoded, uint32 size, const ContentHash& hash)
{
	if (codec == EChunkCodec::None)
	{
		CR_TRY(CheckRawSize(encoded, size));

		return CheckHash(encoded, hash);
	}

	CR_TRY_ASSIGN(const ByteBuffer decoded, DecodeBytes(codec, encoded, size));

	return CheckHash(decoded.ToByteView(), hash);
}

} // namespace CR
